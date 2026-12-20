// The plugin's UI, drawn with LVGL (plugin/ui/LVGL.hpp; docs/release-plan.md,
// "UI"), laid out as the MOD GUI (plugin/modgui/): presets, the model, cards
// for the input and noise gate, MIDI, sustain and the audio output, and the
// notes on, with a keyboard from C2 to C7.
//
// Every control is a host parameter (their definitions are shared with the
// plugin in params.h), so the UI only reads and sets parameters, and the
// "model" state when a file is loaded. The model's name, format and load
// error come from the plugin's Model Loaded, Model Format and Model Error
// outputs.
//
// Presets: the factory presets (as the plugin's programs, which only LV2
// hosts list) and the user's preset files (presets.h), applied by setting
// the parameters and the model they name.
//
// LVGL's state is per instance: makeCurrent() before LVGL calls made outside
// the wrapper's callbacks (parameterChanged, stateChanged, uiFileBrowserSelected).

#include "DistrhoUI.hpp"
#include "factory_presets.h"
#include "params.h"
#include "presets.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

START_NAMESPACE_DISTRHO

using namespace g2m::param;

namespace {

constexpr char kBundledPrefix[] = "bundled:";

constexpr float kMeterMinDb = -60.0f, kMeterMaxDb = 6.0f;  // the meter's scale
constexpr float kTrainingLowDb = -17.0f, kTrainingHighDb = -1.0f;  // where the training audio mostly peaks
constexpr int kKeysLow = 36, kKeysHigh = 96;  // the keyboard: C2 to C7, as the MOD GUI's
constexpr int kWhiteKey = 20;  // a white key's width: the 36 of them fill the notes card
constexpr uint32_t kReleaseFadeMs = 1000;  // a released key fades from red
constexpr int kLogSteps = 1000;  // a logarithmic control's positions

// The MOD GUI's colours
constexpr uint32_t kScreenColor = 0x101c28, kPanelColor = 0x192d3c, kBorderColor = 0x34566b,
                   kWellColor = 0x0b1520, kTitleColor = 0x70c9dc, kDimColor = 0x91aebd, kTealColor = 0x43c69a,
                   kHeldColor = 0x35d786, kReleasedColor = 0xef5350, kWhiteKeyColor = 0xdce6eb,
                   kBlackKeyColor = 0x202d39, kErrorColor = 0xffad9d, kNoteOnColor = 0x173f49,
                   kNoteOnBorder = 0x408c99, kNoteOnText = 0x90e5ee, kNoteOffText = 0x526979;

bool is_black_key(int pitch) {
    int k = pitch % 12;
    return k == 1 || k == 3 || k == 6 || k == 8 || k == 10;
}

// The meter's x for `db`, in percent of its width
int meter_pct(float db) {
    float x = (std::clamp(db, kMeterMinDb, kMeterMaxDb) - kMeterMinDb) / (kMeterMaxDb - kMeterMinDb);
    return static_cast<int>(std::lround(x * 100));
}

lv_color_t key_color(int pitch) { return lv_color_hex(is_black_key(pitch) ? kBlackKeyColor : kWhiteKeyColor); }

// A released key's fade, `v` from 0 (red) to 255 (its own colour); the
// key's pitch is its user data
void fade_key(void* obj, int32_t v) {
    auto* key = static_cast<lv_obj_t*>(obj);
    int pitch = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(key)));
    lv_obj_set_style_bg_color(key, lv_color_mix(key_color(pitch), lv_color_hex(kReleasedColor), static_cast<uint8_t>(v)),
                              0);
}

}  // namespace

class G2mUI : public UI {
public:
    G2mUI() : UI(DISTRHO_UI_DEFAULT_WIDTH, DISTRHO_UI_DEFAULT_HEIGHT) {
        const double scale = getScaleFactor();
        if (d_isNotEqual(scale, 1.0)) {
            setGeometryConstraints(DISTRHO_UI_DEFAULT_WIDTH * scale, DISTRHO_UI_DEFAULT_HEIGHT * scale);
            setSize(DISTRHO_UI_DEFAULT_WIDTH * scale, DISTRHO_UI_DEFAULT_HEIGHT * scale);
        } else {
            setGeometryConstraints(DISTRHO_UI_DEFAULT_WIDTH, DISTRHO_UI_DEFAULT_HEIGHT);
        }
        for (std::uint32_t i = 0; i < kParamCount; ++i) {
            init(i, info_[i]);
            values_[i] = info_[i].ranges.def;
            if (in_presets(i, info_[i])) {
                preset_params_.push_back(i);
                preset_info_.push_back({info_[i].symbol.buffer(), info_[i].ranges.def, info_[i].ranges.min,
                                        info_[i].ranges.max});
            }
        }
        makeCurrent();
        build();
        for (std::uint32_t i = 0; i < kParamCount; ++i) show(i);
        refresh_presets();
    }

protected:
    // The host's value, shown without sending it back
    void parameterChanged(uint32_t index, float value) override {
        if (index >= kParamCount) return;
        makeCurrent();
        bool changed = values_[index] != value;
        values_[index] = value;
        if (changed && preset_ && in_presets(index, info_[index])) mark_changed();
        show(index);
    }

    void stateChanged(const char* key, const char* value) override {
        if (std::strcmp(key, "model") != 0) return;
        makeCurrent();
        if (std::strncmp(value, kBundledPrefix, sizeof kBundledPrefix - 1) != 0) model_file_ = value;
        show_model();
    }

    void uiFileBrowserSelected(const char* filename) override {
        if (!filename) return;
        makeCurrent();
        load_file(filename);
    }

private:
    // A control for parameter `index`, found again by its LVGL objects' user data
    struct Control {
        enum Kind { arc, log_arc, dropdown, stepper, toggle } kind;
        std::uint32_t index;
        float steps = 1;  // a linear arc's positions per unit
        lv_obj_t* obj = nullptr;
        lv_obj_t* value = nullptr;  // the value's label, if any
        lv_obj_t* row = nullptr;  // greyed out when the control is unused
        G2mUI* ui = nullptr;
    };

    // A preset in the menu: a factory one (`path` empty) or a user file
    struct Item {
        std::string name;
        std::string path;
        int factory = -1;
    };

    enum class Dialog { none, save_as, replace, remove };

    // ---- building

    void build() {
        lv_display_t* display = lv_display_get_default();
        lv_display_set_theme(display, lv_theme_default_init(display, lv_color_hex(0x2a8a99),
                                                            lv_palette_main(LV_PALETTE_ORANGE), true,
                                                            LV_FONT_DEFAULT));
        lv_obj_t* screen = lv_screen_active();
        lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(screen, lv_color_hex(kScreenColor), 0);
        column(screen, 10, 8);

        // the title and presets
        lv_obj_t* top = row(screen);
        lv_obj_t* titles = box(top);
        column(titles, 0, 0);
        lv_obj_set_flex_grow(titles, 1);
        lv_obj_t* title = caption(titles, "MidiRiff");
        lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
        small(caption(titles, "POLYPHONIC GUITAR TO MIDI"), kDimColor);
        small(caption(top, "Preset"), kDimColor);
        presets_ = lv_dropdown_create(top);
        lv_obj_set_width(presets_, 220);
        style_dropdown(presets_);
        lv_obj_add_event_cb(presets_, on_presets, LV_EVENT_ALL, this);
        lv_obj_add_event_cb(lv_dropdown_get_list(presets_), on_preset_list, LV_EVENT_RELEASED, this);
        save_ = button(top, "Save", on_save);
        button(top, "Save as", on_save_as);
        delete_ = button(top, "Delete", on_delete);

        // the model
        lv_obj_t* model = card(screen, "Model");
        lv_obj_t* model_row = row(model);
        models_ = lv_dropdown_create(model_row);
        lv_obj_set_width(models_, 240);
        style_dropdown(models_);
        std::string options;
        for (int i = 0; i < kBundledModelCount; ++i) options += std::string(i ? "\n" : "") + kBundledModels[i];
        lv_dropdown_set_options(models_, options.c_str());
        lv_obj_add_event_cb(models_, on_model_choice, LV_EVENT_VALUE_CHANGED, this);
        if (kBundledModelCount == 0) lv_obj_add_state(models_, LV_STATE_DISABLED);
        button(model_row, "Load file...", on_load_file);
        lv_obj_t* status = box(model_row);
        column(status, 0, 0);
        lv_obj_set_flex_grow(status, 1);
        lv_obj_set_style_pad_left(status, 8, 0);
        model_info_ = small(caption(status, ""), kTealColor);
        model_format_ = small(caption(status, ""), kDimColor);
        model_error_ = small(caption(status, ""), kErrorColor);
        for (lv_obj_t* label : {model_info_, model_format_, model_error_}) {
            lv_obj_set_width(label, lv_pct(100));
            lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
        }
        // Stable tracking, how the model's notes are decoded: its name beside the switch, to keep the
        // card's height, with what it costs in a smaller font under the name
        toggle(model_row, kStable, "Stable tracking");
        Control& stable = *controls_.back();
        lv_obj_set_flex_flow(stable.row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(stable.row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(stable.row, 8, 0);
        lv_obj_set_style_margin_top(stable.obj, 0, 0);
        lv_obj_t* stable_text = box(stable.row);
        column(stable_text, 0, 0);
        lv_obj_move_to_index(stable_text, 0);
        lv_obj_set_parent(lv_obj_get_child(stable.row, 1), stable_text);  // the name
        lv_obj_t* latency = small(caption(stable_text, "(adds latency)"), kDimColor);
        lv_obj_set_style_text_font(latency, &lv_font_montserrat_10, 0);

        // the cards, two to a row
        lv_obj_t* grid = row(screen);
        lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_style_pad_row(grid, 8, 0);
        const int half = (DISTRHO_UI_DEFAULT_WIDTH - 2 * 10 - 8) / 2;

        lv_obj_t* input = card(grid, "Input & noise gate", half);
        lv_obj_t* knobs = row(input);
        lv_obj_set_flex_align(knobs, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        arc(knobs, kInputGain, "Gain", 10);
        arc(knobs, kOnsetThreshold, "Onset", 100);
        arc(knobs, kGateThreshold, "Gate", 1);
        arc(knobs, kGateRelease, "Release", 0, true);
        build_meter(input);

        lv_obj_t* midi = card(grid, "MIDI & expression", half);
        lv_obj_t* midi_fields = row(midi);
        lv_obj_set_flex_flow(midi_fields, LV_FLEX_FLOW_ROW_WRAP);
        lv_obj_set_style_pad_row(midi_fields, 8, 0);
        dropdown(midi_fields, kOutputMode, "Output mode");
        stepper(midi_fields, kMidiChannel, "Channel");
        dropdown(midi_fields, kBendMode, "Bend mode");
        stepper(midi_fields, kBendRange, "Range (semitones)");
        for (auto& c : controls_)
            if (lv_obj_get_parent(c->row) == midi_fields) lv_obj_set_width(c->row, lv_pct(48));

        lv_obj_t* sustain = card(grid, "Sustain", half);
        lv_obj_t* sustain_fields = row(sustain);
        lv_obj_set_flex_align(sustain_fields, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_set_flex_grow(dropdown(sustain_fields, kSustainMode, "Mode").row, 1);
        stepper(sustain_fields, kSustainCc, "CC");
        toggle(sustain_fields, kSustain, "Pedal");
        pedal_ = small(caption(sustain, ""), kDimColor);

        lv_obj_t* output = card(grid, "Audio output", half);
        lv_obj_t* output_fields = row(output);
        lv_obj_set_style_pad_column(output_fields, 24, 0);
        arc(output_fields, kOutputLevel, "Level", 10);
        toggle(output_fields, kOutputMute, "Mute");

        build_notes(screen);

        message_ = small(caption(screen, ""), kDimColor);
        lv_obj_set_width(message_, lv_pct(100));
        lv_label_set_long_mode(message_, LV_LABEL_LONG_MODE_DOTS);

        // each row's cards the same height
        lv_obj_update_layout(screen);
        for (auto [a, b] : {std::pair{input, midi}, std::pair{sustain, output}}) {
            int32_t h = std::max(lv_obj_get_height(a), lv_obj_get_height(b));
            lv_obj_set_height(a, h);
            lv_obj_set_height(b, h);
        }
    }

    static void column(lv_obj_t* obj, int pad, int gap) {
        lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(obj, pad, 0);
        lv_obj_set_style_pad_row(obj, gap, 0);
    }

    // An invisible container, sized to its content
    static lv_obj_t* box(lv_obj_t* parent) {
        lv_obj_t* b = lv_obj_create(parent);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        return b;
    }

    static lv_obj_t* row(lv_obj_t* parent) {
        lv_obj_t* r = box(parent);
        lv_obj_set_width(r, lv_pct(100));
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(r, 8, 0);
        return r;
    }

    static lv_obj_t* caption(lv_obj_t* parent, const char* text) {
        lv_obj_t* label = lv_label_create(parent);
        lv_label_set_text(label, text);
        return label;
    }

    // A label in the small font, in `color`
    static lv_obj_t* small(lv_obj_t* label, uint32_t color) {
        lv_obj_set_style_text_font(label, &lv_font_montserrat_12, 0);
        lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
        return label;
    }

    // A panel with its title in capitals, as the MOD GUI's
    static lv_obj_t* card(lv_obj_t* parent, const char* title, int width = 0, lv_obj_t** note = nullptr) {
        lv_obj_t* c = lv_obj_create(parent);
        lv_obj_set_width(c, width ? width : lv_pct(100));
        lv_obj_set_height(c, LV_SIZE_CONTENT);
        lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(c, lv_color_hex(kPanelColor), 0);
        lv_obj_set_style_border_color(c, lv_color_hex(kBorderColor), 0);
        lv_obj_set_style_border_width(c, 1, 0);
        lv_obj_set_style_radius(c, 6, 0);
        lv_obj_set_style_shadow_width(c, 0, 0);
        column(c, 8, 6);
        lv_obj_set_style_pad_hor(c, 10, 0);
        lv_obj_t* head = row(c);
        std::string text = title;
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char ch) { return std::toupper(ch); });
        lv_obj_t* label = small(caption(head, text.c_str()), kTitleColor);
        lv_obj_set_style_text_letter_space(label, 1, 0);
        lv_obj_set_flex_grow(label, 1);
        if (note) *note = small(caption(head, ""), kDimColor);
        return c;
    }

    static void style_dropdown(lv_obj_t* d) {
        lv_obj_set_style_pad_ver(d, 6, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(kWellColor), 0);
        lv_obj_set_style_border_color(d, lv_color_hex(kBorderColor), 0);
    }

    lv_obj_t* button(lv_obj_t* parent, const char* text, lv_event_cb_t cb) {
        lv_obj_t* b = lv_button_create(parent);
        lv_obj_set_style_pad_hor(b, 10, 0);
        lv_obj_set_style_pad_ver(b, 7, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        caption(b, text);
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
        return b;
    }

    // A control with its name above it, as the MOD GUI's fields
    Control& field(lv_obj_t* parent, std::uint32_t index, Control::Kind kind, const char* name) {
        controls_.push_back(std::make_unique<Control>());
        Control& c = *controls_.back();
        c.kind = kind;
        c.index = index;
        c.ui = this;
        c.row = box(parent);
        column(c.row, 0, 3);
        small(caption(c.row, name), kDimColor);
        return c;
    }

    // A knob: the value in an arc, dragged around it; double-click for the default
    void arc(lv_obj_t* parent, std::uint32_t index, const char* name, float steps, bool log = false) {
        Control& c = field(parent, index, log ? Control::log_arc : Control::arc, name);
        lv_obj_set_width(c.row, 84);
        lv_obj_set_flex_align(c.row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        c.steps = steps;
        c.obj = lv_arc_create(c.row);
        lv_obj_set_size(c.obj, 52, 52);
        const ParameterRanges& r = info_[index].ranges;
        lv_arc_set_range(c.obj, 0, log ? kLogSteps : static_cast<int32_t>(std::lround((r.max - r.min) * steps)));
        lv_obj_set_style_arc_width(c.obj, 5, LV_PART_MAIN);
        lv_obj_set_style_arc_width(c.obj, 5, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(c.obj, lv_color_hex(kWellColor), LV_PART_MAIN);
        lv_obj_set_style_arc_color(c.obj, lv_color_hex(kTealColor), LV_PART_INDICATOR);
        lv_obj_set_style_pad_all(c.obj, 2, LV_PART_KNOB);
        lv_obj_set_style_bg_color(c.obj, lv_color_hex(0xd8e7ef), LV_PART_KNOB);
        lv_obj_set_style_shadow_width(c.obj, 0, LV_PART_KNOB);
        lv_obj_add_flag(c.obj, LV_OBJ_FLAG_ADV_HITTEST);  // the ring only
        lv_obj_set_user_data(c.obj, &c);
        lv_obj_add_event_cb(c.obj, on_arc, LV_EVENT_ALL, &c);
        c.value = small(caption(c.row, ""), kTitleColor);
    }

    Control& dropdown(lv_obj_t* parent, std::uint32_t index, const char* name) {
        Control& c = field(parent, index, Control::dropdown, name);
        c.obj = lv_dropdown_create(c.row);
        lv_obj_set_width(c.obj, lv_pct(100));
        lv_obj_set_width(c.row, 150);
        style_dropdown(c.obj);
        std::string options;
        const ParameterEnumerationValues& e = info_[index].enumValues;
        for (int k = 0; k < e.count; ++k) options += std::string(k ? "\n" : "") + e.values[k].label.buffer();
        lv_dropdown_set_options(c.obj, options.c_str());
        lv_obj_add_event_cb(c.obj, on_dropdown, LV_EVENT_VALUE_CHANGED, &c);
        return c;
    }

    void stepper(lv_obj_t* parent, std::uint32_t index, const char* name) {
        Control& c = field(parent, index, Control::stepper, name);
        lv_obj_t* steps = row(c.row);
        lv_obj_set_width(steps, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_column(steps, 4, 0);
        lv_obj_t* minus = lv_button_create(steps);
        caption(minus, "-");
        c.value = caption(steps, "");
        lv_obj_set_width(c.value, 36);
        lv_obj_set_style_text_align(c.value, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_t* plus = lv_button_create(steps);
        caption(plus, "+");
        for (lv_obj_t* b : {minus, plus}) {
            lv_obj_set_size(b, 30, 30);
            lv_obj_set_style_pad_all(b, 0, 0);
            lv_obj_set_style_shadow_width(b, 0, 0);
            lv_obj_center(lv_obj_get_child(b, 0));
            lv_obj_set_user_data(b, reinterpret_cast<void*>(static_cast<intptr_t>(b == plus ? 1 : -1)));
            lv_obj_add_event_cb(b, on_step, LV_EVENT_CLICKED, &c);
            lv_obj_add_event_cb(b, on_step, LV_EVENT_LONG_PRESSED_REPEAT, &c);
        }
        c.obj = minus;
    }

    void toggle(lv_obj_t* parent, std::uint32_t index, const char* name) {
        Control& c = field(parent, index, Control::toggle, name);
        c.obj = lv_switch_create(c.row);
        lv_obj_set_size(c.obj, 48, 24);
        lv_obj_set_style_margin_top(c.obj, 3, 0);
        lv_obj_add_event_cb(c.obj, on_toggle, LV_EVENT_VALUE_CHANGED, &c);
    }

    // The input meter: the level the model hears, the training range in it
    // and marked under it, and the gate threshold (at the model's level:
    // plus the Input Gain)
    void build_meter(lv_obj_t* parent) {
        lv_obj_t* line = row(parent);
        lv_obj_set_flex_align(line, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_t* area = box(line);
        lv_obj_set_flex_grow(area, 1);
        column(area, 0, 2);
        meter_ = box(area);
        lv_obj_set_size(meter_, lv_pct(100), 12);
        lv_obj_remove_flag(meter_, LV_OBJ_FLAG_CLICKABLE);
        level_ = lv_bar_create(meter_);
        lv_obj_set_size(level_, lv_pct(100), 12);
        lv_bar_set_range(level_, static_cast<int32_t>(kMeterMinDb), static_cast<int32_t>(kMeterMaxDb));
        lv_obj_set_style_radius(level_, 3, LV_PART_MAIN);
        lv_obj_set_style_radius(level_, 3, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(level_, lv_color_hex(kWellColor), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(level_, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_bg_color(level_, lv_color_hex(kTealColor), LV_PART_INDICATOR);
        lv_obj_t* band = box(meter_);
        lv_obj_set_style_bg_color(band, lv_color_hex(0xd8e7ef), 0);
        lv_obj_set_style_bg_opa(band, LV_OPA_20, 0);
        lv_obj_set_style_border_side(band, static_cast<lv_border_side_t>(LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_RIGHT), 0);
        lv_obj_set_style_border_width(band, 1, 0);
        lv_obj_set_style_border_color(band, lv_color_hex(0xd8e7ef), 0);
        lv_obj_set_pos(band, lv_pct(meter_pct(kTrainingLowDb)), 0);
        lv_obj_set_size(band, lv_pct(meter_pct(kTrainingHighDb) - meter_pct(kTrainingLowDb)), 12);
        gate_mark_ = box(meter_);
        lv_obj_set_style_bg_color(gate_mark_, lv_palette_main(LV_PALETTE_ORANGE), 0);
        lv_obj_set_style_bg_opa(gate_mark_, LV_OPA_COVER, 0);
        lv_obj_set_size(gate_mark_, 2, 12);
        lv_obj_t* scale = box(area);
        lv_obj_set_size(scale, lv_pct(100), 14);
        for (float db : {kTrainingLowDb, kTrainingHighDb}) {
            char text[8];
            std::snprintf(text, sizeof text, "%.0f", db);
            lv_obj_t* mark = small(caption(scale, text), kDimColor);
            lv_obj_set_x(mark, lv_pct(meter_pct(db)));
            lv_obj_set_style_translate_x(mark, lv_pct(-50), 0);
        }
        level_text_ = small(caption(line, ""), kDimColor);
        lv_obj_set_width(level_text_, 62);
        lv_obj_set_style_text_align(level_text_, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_t* legend = small(caption(parent, "Band: training range. Orange: gate."), kDimColor);
        lv_obj_set_style_text_opa(legend, LV_OPA_70, 0);
    }

    // The notes on: one box per note slot (the lowest six), and a keyboard
    // from C2 to C7, green while a note is on, fading from red once it ends
    void build_notes(lv_obj_t* parent) {
        lv_obj_t* notes = card(parent, "Active notes", 0, &notes_text_);
        lv_obj_t* slots = row(notes);
        lv_obj_set_flex_align(slots, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        const int keys_width = kWhiteKey * 36;
        for (int slot = 0; slot < kNoteSlots; ++slot) {
            lv_obj_t* s = lv_label_create(slots);
            lv_obj_set_size(s, (keys_width - 5 * 8) / kNoteSlots, LV_SIZE_CONTENT);
            lv_obj_set_style_pad_ver(s, 6, 0);
            lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_font(s, &lv_font_montserrat_16, 0);
            lv_obj_set_style_radius(s, 4, 0);
            lv_obj_set_style_border_width(s, 1, 0);
            lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
            slots_.push_back(s);
        }
        lv_obj_t* head = row(notes);
        lv_obj_set_style_pad_top(head, 4, 0);
        lv_obj_t* label = small(caption(head, "NOTE ACTIVITY"), kTitleColor);
        lv_obj_set_style_text_letter_space(label, 1, 0);
        lv_obj_set_flex_grow(label, 1);
        for (auto [color, text] : {std::pair{kHeldColor, "Held"}, std::pair{kReleasedColor, "Released"}}) {
            lv_obj_t* swatch = box(head);
            lv_obj_set_size(swatch, 8, 8);
            lv_obj_set_style_radius(swatch, 2, 0);
            lv_obj_set_style_bg_color(swatch, lv_color_hex(color), 0);
            lv_obj_set_style_bg_opa(swatch, LV_OPA_COVER, 0);
            small(caption(head, text), kDimColor);
        }
        lv_obj_t* keyboard = box(notes);
        lv_obj_set_size(keyboard, keys_width, 56);
        lv_obj_t* octaves = box(notes);
        lv_obj_set_size(octaves, keys_width, 14);
        keys_.assign(kKeysHigh - kKeysLow + 1, nullptr);
        int white = 0;
        for (int black = 0; black < 2; ++black)  // the black keys over the white ones
            for (int pitch = kKeysLow; pitch <= kKeysHigh; ++pitch) {
                if (is_black_key(pitch) != (black == 1)) continue;
                lv_obj_t* key = box(keyboard);
                lv_obj_set_style_bg_opa(key, LV_OPA_COVER, 0);
                lv_obj_set_style_bg_color(key, key_color(pitch), 0);
                lv_obj_set_style_border_width(key, 1, 0);
                lv_obj_set_style_border_color(key, lv_color_hex(kPanelColor), 0);
                lv_obj_set_style_radius(key, 2, 0);
                lv_obj_set_user_data(key, reinterpret_cast<void*>(static_cast<intptr_t>(pitch)));
                if (black) {
                    int left = 0;  // the white keys below it
                    for (int p = kKeysLow; p < pitch; ++p) left += !is_black_key(p);
                    lv_obj_set_pos(key, left * kWhiteKey - 6, 0);
                    lv_obj_set_size(key, 12, 34);
                } else {
                    lv_obj_set_pos(key, white * kWhiteKey, 0);
                    lv_obj_set_size(key, kWhiteKey, 56);
                    if (pitch % 12 == 0) {
                        char name[g2m::kNoteNameSize];
                        g2m::note_name(pitch, name);
                        lv_obj_t* octave = small(caption(octaves, name), kDimColor);
                        lv_obj_set_x(octave, white * kWhiteKey + kWhiteKey / 2);
                        lv_obj_set_style_translate_x(octave, lv_pct(-50), 0);
                    }
                    ++white;
                }
                keys_[pitch - kKeysLow] = key;
            }
    }

    // ---- showing values

    void show(std::uint32_t index) {
        for (auto& c : controls_)
            if (c->index == index) show(*c);
        switch (index) {
            case kInputLevel:
            case kInputGain:
            case kGateThreshold:
                show_meter();
                break;
            case kOutputMode:
                show_used();
                break;
            case kSustainState: {
                bool down = values_[kSustainState] >= 0.5f;
                lv_label_set_text(pedal_, down ? "Pedal down" : "Pedal released");
                lv_obj_set_style_text_color(pedal_, lv_color_hex(down ? kHeldColor : kDimColor), 0);
                break;
            }
            case kModelLoaded:
            case kModelFormat:
            case kModelError:
                show_model();
                break;
            default:
                if (index == kNoteCount || (index >= kNote1 && index < kNote1 + kNoteSlots)) show_notes();
        }
    }

    void show(Control& c) {
        float v = values_[c.index];
        const ParameterRanges& r = info_[c.index].ranges;
        switch (c.kind) {
            case Control::arc:
                lv_arc_set_value(c.obj, static_cast<int32_t>(std::lround((v - r.min) * c.steps)));
                break;
            case Control::log_arc:
                lv_arc_set_value(c.obj, static_cast<int32_t>(std::lround(std::log(v / r.min) / std::log(r.max / r.min) * kLogSteps)));
                break;
            case Control::dropdown:
                lv_dropdown_set_selected(c.obj, static_cast<uint32_t>(std::max(0L, std::lround(v - r.min))));
                break;
            case Control::toggle:
                if (v >= 0.5f) lv_obj_add_state(c.obj, LV_STATE_CHECKED);
                else lv_obj_remove_state(c.obj, LV_STATE_CHECKED);
                break;
            case Control::stepper:
                break;
        }
        if (c.value) lv_label_set_text(c.value, text(c.index, v).c_str());
    }

    // A value as the host shows it: its label, or the number and unit
    std::string text(std::uint32_t index, float v) const {
        const Parameter& p = info_[index];
        for (int k = 0; k < p.enumValues.count; ++k)
            if (std::fabs(p.enumValues.values[k].value - v) < 1e-4f) return p.enumValues.values[k].label.buffer();
        char buf[48];
        const char* unit = p.unit.buffer();
        bool whole = (p.hints & kParameterIsInteger) || std::strcmp(unit, "ms") == 0;
        std::snprintf(buf, sizeof buf, whole ? "%.0f" : index == kOnsetThreshold ? "%.2f" : "%.1f", v);
        std::string out = buf;
        if (*unit && std::strcmp(unit, "semitones") != 0) out += std::string(" ") + unit;
        return out;
    }

    void show_meter() {
        float db = values_[kInputLevel];
        lv_bar_set_value(level_, static_cast<int32_t>(std::lround(std::max(db, kMeterMinDb))), LV_ANIM_OFF);
        char buf[32];
        if (db < kMeterMinDb) std::snprintf(buf, sizeof buf, "< %.0f dB", kMeterMinDb);
        else std::snprintf(buf, sizeof buf, "%.1f dB", db);
        lv_label_set_text(level_text_, buf);
        float gate = values_[kGateThreshold] + values_[kInputGain];
        bool shown = values_[kGateThreshold] > g2m::kGateOff && gate >= kMeterMinDb && gate <= kMeterMaxDb;
        if (shown) lv_obj_remove_flag(gate_mark_, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(gate_mark_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_x(gate_mark_, lv_pct(meter_pct(gate)));
    }

    // The MIDI Channel is for plain output only (the Bend Range is for both)
    void show_used() {
        bool mpe = values_[kOutputMode] >= 0.5f;
        for (auto& c : controls_) {
            if (c->index != kMidiChannel) continue;
            bool unused = mpe;
            lv_obj_set_style_opa(c->row, unused ? LV_OPA_50 : LV_OPA_COVER, 0);
            lv_obj_t* steps = lv_obj_get_child(c->row, 1);
            for (uint32_t k = 0; k < lv_obj_get_child_count(steps); ++k) {
                lv_obj_t* child = lv_obj_get_child(steps, k);
                if (unused) lv_obj_add_state(child, LV_STATE_DISABLED);
                else lv_obj_remove_state(child, LV_STATE_DISABLED);
            }
        }
    }

    void show_notes() {
        bool on[128] = {};
        int shown = 0;
        for (int slot = 0; slot < kNoteSlots; ++slot) {
            int pitch = static_cast<int>(std::lround(values_[kNote1 + slot]));
            bool valid = pitch >= 0 && pitch <= 127;
            char name[g2m::kNoteNameSize] = "-";
            if (valid) {
                on[pitch] = true;
                g2m::note_name(pitch, name);
                ++shown;
            }
            lv_obj_t* s = slots_[static_cast<std::size_t>(slot)];
            lv_label_set_text(s, name);
            lv_obj_set_style_bg_color(s, lv_color_hex(valid ? kNoteOnColor : kWellColor), 0);
            lv_obj_set_style_border_color(s, lv_color_hex(valid ? kNoteOnBorder : kBorderColor), 0);
            lv_obj_set_style_text_color(s, lv_color_hex(valid ? kNoteOnText : kNoteOffText), 0);
        }
        int count = std::max(shown, static_cast<int>(std::lround(values_[kNoteCount])));
        char text[32];
        std::snprintf(text, sizeof text, count == 1 ? "1 note on" : "%d notes on", count);
        lv_label_set_text(notes_text_, text);
        for (int pitch = kKeysLow; pitch <= kKeysHigh; ++pitch) {
            bool& held = held_[pitch];
            if (on[pitch] == held) continue;
            held = on[pitch];
            lv_obj_t* key = keys_[static_cast<std::size_t>(pitch - kKeysLow)];
            lv_anim_delete(key, fade_key);
            if (held) {
                lv_obj_set_style_bg_color(key, lv_color_hex(kHeldColor), 0);
                continue;
            }
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, key);
            lv_anim_set_exec_cb(&a, fade_key);
            lv_anim_set_values(&a, 0, 255);
            lv_anim_set_duration(&a, kReleaseFadeMs);
            lv_anim_start(&a);
        }
    }

    void show_model() {
        int loaded = static_cast<int>(std::lround(values_[kModelLoaded]));
        if (loaded >= 1 && loaded <= kBundledModelCount) {
            lv_dropdown_set_text(models_, nullptr);
            lv_dropdown_set_selected(models_, static_cast<uint32_t>(loaded - 1));
            model_name_ = kBundledModels[loaded - 1];
        } else {
            model_name_ = loaded == 0 ? std::filesystem::path(model_file_).filename().string() : "No model";
            if (model_name_.empty()) model_name_ = "Model file";
            lv_dropdown_set_text(models_, model_name_.c_str());  // kept: LVGL holds the pointer
        }
        lv_label_set_text(model_info_, loaded >= 0 ? ("Loaded: " + model_name_).c_str() : "No model loaded");
        lv_obj_set_style_text_color(model_info_, lv_color_hex(loaded >= 0 ? kTealColor : kDimColor), 0);
        char info[32] = "";
        int format = static_cast<int>(std::lround(values_[kModelFormat]));
        if (loaded >= 0 && format > 0) std::snprintf(info, sizeof info, "Format %d", format);
        lv_label_set_text(model_format_, info);
        int error = static_cast<int>(std::lround(values_[kModelError]));
        lv_label_set_text(model_error_, error == kModelUnloadable ? "Couldn't load the model chosen; this one plays on."
                                        : error == kModelWrongRate ? "The host isn't at 48 kHz: no MIDI."
                                                                   : "");
        if (error == kModelOk) lv_obj_add_flag(model_error_, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(model_error_, LV_OBJ_FLAG_HIDDEN);
    }

    // ---- changing values

    void begin(std::uint32_t index) { editParameter(index, true); }
    void end(std::uint32_t index) { editParameter(index, false); }

    void set(std::uint32_t index, float value) {
        const ParameterRanges& r = info_[index].ranges;
        value = std::clamp(value, r.min, r.max);
        if (value != values_[index] && preset_ && in_presets(index, info_[index])) mark_changed();
        values_[index] = value;
        setParameterValue(index, value);
        show(index);
    }

    // One host gesture
    void change(std::uint32_t index, float value) {
        begin(index);
        set(index, value);
        end(index);
    }

    void load_file(const std::string& path) {
        change(kModelChoice, 0);  // "Model file", so the loader leaves it be
        model_file_ = path;
        setState("model", path.c_str());
        show_model();
    }

    // A preset's model: "bundled:<name>" or a file. A missing one keeps the
    // current model, with a warning.
    std::string apply_model(const std::string& model) {
        if (model.compare(0, sizeof kBundledPrefix - 1, kBundledPrefix) == 0) {
            std::string name = current_bundled_name(model.substr(sizeof kBundledPrefix - 1));
            for (int i = 0; i < kBundledModelCount; ++i)
                if (name == kBundledModels[i]) {
                    change(kModelChoice, static_cast<float>(i + 1));
                    return {};
                }
            return "its model " + name + " isn't bundled; the current model plays on";
        }
        std::error_code ec;
        if (!std::filesystem::is_regular_file(model, ec)) return "its model file is missing; the current model plays on";
        load_file(model);
        return {};
    }

    static void on_arc(lv_event_t* e) {
        auto* c = static_cast<Control*>(lv_event_get_user_data(e));
        G2mUI* ui = c->ui;
        const ParameterRanges& r = ui->info_[c->index].ranges;
        switch (lv_event_get_code(e)) {
            case LV_EVENT_PRESSED:
                ui->begin(c->index);
                break;
            case LV_EVENT_VALUE_CHANGED: {
                float pos = static_cast<float>(lv_arc_get_value(c->obj));
                float v = c->kind == Control::log_arc ? r.min * std::pow(r.max / r.min, pos / kLogSteps)
                                                      : r.min + pos / c->steps;
                ui->set(c->index, v);
                break;
            }
            case LV_EVENT_RELEASED:
            case LV_EVENT_PRESS_LOST:
                ui->end(c->index);
                break;
            case LV_EVENT_DOUBLE_CLICKED:  // back to the default
                ui->change(c->index, r.def);
                break;
            default:
                break;
        }
    }

    static void on_dropdown(lv_event_t* e) {
        auto* c = static_cast<Control*>(lv_event_get_user_data(e));
        c->ui->change(c->index, c->ui->info_[c->index].ranges.min + static_cast<float>(lv_dropdown_get_selected(c->obj)));
    }

    static void on_step(lv_event_t* e) {
        auto* c = static_cast<Control*>(lv_event_get_user_data(e));
        auto* b = static_cast<lv_obj_t*>(lv_event_get_target(e));
        auto step = static_cast<float>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(b)));
        c->ui->change(c->index, c->ui->values_[c->index] + step);
    }

    static void on_toggle(lv_event_t* e) {
        auto* c = static_cast<Control*>(lv_event_get_user_data(e));
        c->ui->change(c->index, lv_obj_has_state(c->obj, LV_STATE_CHECKED) ? 1.0f : 0.0f);
    }

    static void on_model_choice(lv_event_t* e) {
        auto* ui = static_cast<G2mUI*>(lv_event_get_user_data(e));
        ui->change(kModelChoice, static_cast<float>(lv_dropdown_get_selected(ui->models_) + 1));
    }

    static void on_load_file(lv_event_t* e) {
        auto* ui = static_cast<G2mUI*>(lv_event_get_user_data(e));
        FileBrowserOptions options;
        options.title = "Load a model (.g2m)";
        std::string dir;
        if (!ui->model_file_.empty()) dir = std::filesystem::path(ui->model_file_).parent_path().string();
        if (!dir.empty()) options.startDir = dir.c_str();
        if (!ui->openFileBrowser(options)) ui->message("This host has no file browser for plugins.");
    }

    // ---- presets

    void refresh_presets() {
        items_.clear();
        const auto& factory = g2m::presets::factory_presets();
        for (std::size_t i = 0; i < factory.size(); ++i) items_.push_back({factory[i].name, {}, static_cast<int>(i)});
        dir_ = g2m::presets::user_dir();
        g2m::presets::migrate(g2m::presets::old_user_dir(), dir_);  // presets saved before the rename to MidiRiff
        if (!dir_.empty())
            for (const auto& entry : g2m::presets::list(dir_)) items_.push_back({entry.name, entry.path, -1});
        std::string options;
        for (std::size_t i = 0; i < items_.size(); ++i) {
            std::string name = items_[i].name;
            std::replace(name.begin(), name.end(), '\n', ' ');
            options += (i ? "\n" : "") + name + (items_[i].factory >= 0 ? " (factory)" : "");
        }
        lv_dropdown_set_options(presets_, options.c_str());
        show_preset();
    }

    void show_preset() {
        preset_text_ = preset_ ? preset_name_ + (preset_changed_ ? " *" : "") : "Choose a preset";
        lv_dropdown_set_text(presets_, preset_text_.c_str());  // kept: LVGL holds the pointer
        for (std::size_t k = 0; preset_ && k < items_.size(); ++k)
            if (items_[k].path == preset_path_ && items_[k].name == preset_name_)
                lv_dropdown_set_selected(presets_, static_cast<uint32_t>(k));
        bool user = preset_ && !preset_path_.empty();
        for (lv_obj_t* b : {save_, delete_}) {
            if (user) lv_obj_remove_state(b, LV_STATE_DISABLED);
            else lv_obj_add_state(b, LV_STATE_DISABLED);
        }
    }

    void mark_changed() {
        if (preset_changed_) return;
        preset_changed_ = true;
        show_preset();
    }

    void apply(const Item& item) {
        g2m::presets::Preset preset;
        std::string error;
        if (item.factory >= 0) {
            preset = g2m::presets::factory_presets()[static_cast<std::size_t>(item.factory)];
        } else if (!g2m::presets::load(item.path, preset, error)) {
            message("Couldn't load " + item.name + ": " + error);
            return;
        }
        std::vector<float> v = g2m::presets::values(preset, preset_info_);
        for (std::size_t i = 0; i < v.size(); ++i) change(preset_params_[i], v[i]);
        std::string warning = preset.model.empty() ? std::string() : apply_model(preset.model);
        preset_ = true;
        preset_changed_ = false;
        preset_name_ = item.name;
        preset_path_ = item.path;
        show_preset();
        message(warning.empty() ? "Loaded " + item.name : "Loaded " + item.name + ", but " + warning + ".");
    }

    // The current settings as a preset named `name`
    g2m::presets::Preset current(const std::string& name) const {
        g2m::presets::Preset p;
        p.name = name;
        for (std::uint32_t i : preset_params_) p.parameters.emplace_back(info_[i].symbol.buffer(), values_[i]);
        int loaded = static_cast<int>(std::lround(values_[kModelLoaded]));
        if (loaded >= 1 && loaded <= kBundledModelCount) p.model = std::string(kBundledPrefix) + kBundledModels[loaded - 1];
        else if (loaded == 0) p.model = model_file_;
        return p;
    }

    void save(const std::string& name) {
        std::string error;
        if (!g2m::presets::save(dir_, current(name), error)) {
            message("Couldn't save: " + error);
            return;
        }
        refresh_presets();
        preset_ = true;
        preset_changed_ = false;
        preset_name_ = name;
        preset_path_ = (std::filesystem::path(dir_) / g2m::presets::file_name(name)).string();
        show_preset();
        message("Saved " + name);
    }

    static void on_presets(lv_event_t* e) {
        auto* ui = static_cast<G2mUI*>(lv_event_get_user_data(e));
        lv_event_code_t code = lv_event_get_code(e);
        if (code == LV_EVENT_PRESSED && !lv_dropdown_is_open(ui->presets_)) {
            ui->refresh_presets();  // files saved elsewhere
            ui->picked_before_ = lv_dropdown_get_selected(ui->presets_);
        }
        if (code != LV_EVENT_VALUE_CHANGED) return;
        std::size_t k = lv_dropdown_get_selected(ui->presets_);
        if (k < ui->items_.size()) ui->apply(ui->items_[k]);
    }

    // The same preset picked again (no VALUE_CHANGED): applied again
    static void on_preset_list(lv_event_t* e) {
        auto* ui = static_cast<G2mUI*>(lv_event_get_user_data(e));
        std::size_t k = lv_dropdown_get_selected(ui->presets_);
        if (!lv_dropdown_is_open(ui->presets_) && k == ui->picked_before_ && k < ui->items_.size())
            ui->apply(ui->items_[k]);
    }

    static void on_save(lv_event_t* e) {
        auto* ui = static_cast<G2mUI*>(lv_event_get_user_data(e));
        if (ui->preset_ && !ui->preset_path_.empty()) ui->save(ui->preset_name_);
    }

    static void on_save_as(lv_event_t* e) {
        auto* ui = static_cast<G2mUI*>(lv_event_get_user_data(e));
        if (ui->dir_.empty()) {
            ui->message("No folder for user presets (HOME isn't set).");
            return;
        }
        lv_obj_t* box = ui->dialog(Dialog::save_as, "Save preset as", "Ok");
        ui->name_ = lv_textarea_create(lv_msgbox_get_content(box));
        lv_textarea_set_one_line(ui->name_, true);
        lv_obj_set_width(ui->name_, lv_pct(100));
        lv_textarea_set_placeholder_text(ui->name_, "Preset name");
        if (ui->preset_ && !ui->preset_path_.empty()) lv_textarea_set_text(ui->name_, ui->preset_name_.c_str());
        lv_obj_add_event_cb(ui->name_, on_dialog, LV_EVENT_READY, ui);  // Enter
        lv_group_focus_obj(ui->name_);
        lv_obj_add_state(ui->name_, LV_STATE_FOCUSED);
    }

    static void on_delete(lv_event_t* e) {
        auto* ui = static_cast<G2mUI*>(lv_event_get_user_data(e));
        if (!ui->preset_ || ui->preset_path_.empty()) return;
        lv_obj_t* box = ui->dialog(Dialog::remove, "Delete preset", "Delete");
        lv_msgbox_add_text(box, ("Delete the preset \"" + ui->preset_name_ + "\"? Its file is removed.").c_str());
    }

    // A modal dialog with Cancel and `ok`; on_dialog does what `kind` says
    lv_obj_t* dialog(Dialog kind, const char* title, const char* ok) {
        dialog_kind_ = kind;
        dialog_ = lv_msgbox_create(nullptr);
        lv_obj_set_width(dialog_, 360);
        lv_msgbox_add_title(dialog_, title);
        lv_obj_add_event_cb(lv_msgbox_add_footer_button(dialog_, "Cancel"), on_dialog_cancel, LV_EVENT_CLICKED, this);
        lv_obj_add_event_cb(lv_msgbox_add_footer_button(dialog_, ok), on_dialog, LV_EVENT_CLICKED, this);
        return dialog_;
    }

    void close_dialog() {
        if (dialog_) lv_msgbox_close_async(dialog_);
        dialog_ = nullptr;
        name_ = nullptr;
        dialog_kind_ = Dialog::none;
    }

    static void on_dialog_cancel(lv_event_t* e) { static_cast<G2mUI*>(lv_event_get_user_data(e))->close_dialog(); }

    static void on_dialog(lv_event_t* e) {
        auto* ui = static_cast<G2mUI*>(lv_event_get_user_data(e));
        switch (ui->dialog_kind_) {
            case Dialog::save_as: {
                std::string name = lv_textarea_get_text(ui->name_);
                if (g2m::presets::file_name(name).empty()) {
                    ui->message("The preset needs a name.");
                    return;
                }
                ui->close_dialog();
                std::error_code ec;
                if (std::filesystem::exists(std::filesystem::path(ui->dir_) / g2m::presets::file_name(name), ec)) {
                    ui->pending_name_ = name;
                    lv_obj_t* box = ui->dialog(Dialog::replace, "Replace preset", "Replace");
                    lv_msgbox_add_text(box, ("A preset \"" + name + "\" is saved already. Replace it?").c_str());
                    return;
                }
                ui->save(name);
                break;
            }
            case Dialog::replace:
                ui->close_dialog();
                ui->save(ui->pending_name_);
                break;
            case Dialog::remove: {
                ui->close_dialog();
                std::string name = ui->preset_name_;
                if (!g2m::presets::remove(ui->preset_path_)) {
                    ui->message("Couldn't delete " + name);
                    return;
                }
                ui->preset_ = false;
                ui->preset_path_.clear();
                ui->refresh_presets();
                ui->message("Deleted " + name);
                break;
            }
            case Dialog::none:
                break;
        }
    }

    void message(const std::string& text) { lv_label_set_text(message_, text.c_str()); }

    Parameter info_[kParamCount];
    float values_[kParamCount] = {};
    std::vector<std::uint32_t> preset_params_;  // the parameters presets set, with preset_info_
    std::vector<g2m::presets::ParameterInfo> preset_info_;
    std::vector<std::unique_ptr<Control>> controls_;
    std::string model_file_;  // the last model file named in the "model" state
    std::string model_name_;  // the models menu's text

    std::vector<Item> items_;  // the presets menu
    std::string dir_;  // the user's presets
    bool preset_ = false;  // a preset was chosen or saved
    bool preset_changed_ = false;  // and a parameter has changed since
    std::string preset_name_, preset_path_, preset_text_;
    std::size_t picked_before_ = 0;  // the menu's selection when it was opened
    Dialog dialog_kind_ = Dialog::none;
    lv_obj_t* dialog_ = nullptr;
    lv_obj_t* name_ = nullptr;  // the Save as dialog's text box
    std::string pending_name_;  // the name to save once replacing it is confirmed

    lv_obj_t* presets_ = nullptr;
    lv_obj_t* save_ = nullptr;
    lv_obj_t* delete_ = nullptr;
    lv_obj_t* models_ = nullptr;
    lv_obj_t* model_info_ = nullptr;  // the model playing
    lv_obj_t* model_format_ = nullptr;
    lv_obj_t* model_error_ = nullptr;
    lv_obj_t* message_ = nullptr;
    lv_obj_t* meter_ = nullptr;
    lv_obj_t* level_ = nullptr;
    lv_obj_t* level_text_ = nullptr;
    lv_obj_t* gate_mark_ = nullptr;
    lv_obj_t* pedal_ = nullptr;  // the pedal's state
    lv_obj_t* notes_text_ = nullptr;  // how many notes are on
    std::vector<lv_obj_t*> slots_;  // the notes on, lowest first
    std::vector<lv_obj_t*> keys_;  // kKeysLow to kKeysHigh
    bool held_[128] = {};  // the keys shown held

    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(G2mUI)
};

UI* createUI() {
    return new G2mUI();
}

END_NAMESPACE_DISTRHO
