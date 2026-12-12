# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate MOD select options from the compiled plugin's LV2 metadata."""
import argparse
from html import escape
from pathlib import Path
import re
import sys

from rdflib import Graph, Namespace, RDF, RDFS, Literal, URIRef

LV2 = Namespace("http://lv2plug.in/ns/lv2core#")
PLUGIN = URIRef("https://github.com/gwaggott/midiriff")
MARKER = "@LV2_OPTIONS@"
SELECT = re.compile(r'(<select\b[^>]*>)(.*?)(</select>)', re.DOTALL)
SYMBOL = re.compile(r'\bmod-port-symbol="([^"]+)"')


def one(graph, subject, predicate):
    values = list(graph.objects(subject, predicate))
    if len(values) != 1:
        raise ValueError(f"{subject}: expected one {predicate}, got {len(values)}")
    return values[0]


def integer(value):
    if not isinstance(value, Literal):
        raise ValueError(f"Expected integer literal, got {value}")
    number = value.toPython()
    if isinstance(number, bool) or not isinstance(number, int):
        raise ValueError(f"Expected integer literal, got {value}")
    return number


def port_options(graph, symbol):
    ports = [p for p in graph.objects(PLUGIN, LV2.port)
             if (p, LV2.symbol, Literal(symbol)) in graph]
    if len(ports) != 1:
        raise ValueError(f"{symbol}: expected exactly one LV2 port")
    port = ports[0]
    if not all((port, RDF.type, kind) in graph
               for kind in (LV2.InputPort, LV2.ControlPort)):
        raise ValueError(f"{symbol}: not an input control port")
    low = integer(one(graph, port, LV2.minimum))
    high = integer(one(graph, port, LV2.maximum))
    default = integer(one(graph, port, LV2.default))
    if not low <= default <= high:
        raise ValueError(f"{symbol}: invalid range/default")
    properties = set(graph.objects(port, LV2.portProperty))
    labels = {}
    for point in graph.objects(port, LV2.scalePoint):
        value = integer(one(graph, point, RDF.value))
        label = one(graph, point, RDFS.label)
        if value in labels or not low <= value <= high or not isinstance(label, Literal):
            raise ValueError(f"{symbol}: invalid or duplicate scale point {value}")
        labels[value] = str(label)

    if LV2.enumeration in properties or symbol == "model_choice":
        # DPF omits lv2:enumeration for a single scale point (no bundled models).
        if not labels or default not in labels:
            raise ValueError(f"{symbol}: missing enumeration/default")
        if symbol == "model_choice":
            if 0 not in labels:
                raise ValueError("model_choice: missing external model state")
            del labels[0]  # No file browser in MOD GUI.
        return sorted(labels.items())
    if LV2.toggled in properties:
        if (low, high) != (0, 1):
            raise ValueError(f"{symbol}: invalid toggle range")
        return [(0, labels.get(0, "Off")), (1, labels.get(1, "On"))]
    if LV2.integer in properties:
        if high - low > 4096:
            raise ValueError(f"{symbol}: integer range too large for a dropdown")
        return [(n, labels.get(n, str(n))) for n in range(low, high + 1)]
    raise ValueError(f"{symbol}: unsupported dropdown parameter")


def render(graph, template):
    seen = set()

    def replace(match):
        opening, body, closing = match.groups()
        symbol_match = SYMBOL.search(opening)
        if not symbol_match or body.strip() != MARKER:
            raise ValueError("Every select must bind a port and contain @LV2_OPTIONS@")
        symbol = symbol_match.group(1)
        if symbol in seen:
            raise ValueError(f"Duplicate select for {symbol}")
        seen.add(symbol)
        options = port_options(graph, symbol)
        if not options and symbol != "model_choice":
            raise ValueError(f"{symbol}: empty dropdown")
        return opening + "".join(
            f'<option value="{value}">{escape(label)}</option>'
            for value, label in options
        ) + closing

    output = SELECT.sub(replace, template)
    if not seen or MARKER in output:
        raise ValueError("Missing or unresolved dropdown template")
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ttl", type=Path, required=True)
    parser.add_argument("--template", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    try:
        graph = Graph()
        graph.parse(str(args.ttl), format="turtle")
        result = render(graph, args.template.read_text(encoding="utf-8")).encode("utf-8")
        current = args.output.read_bytes() if args.output.exists() else None
        if args.check:
            if current != result:
                raise ValueError("Generated HTML differs from compiled LV2 metadata/template")
        elif current != result:
            args.output.parent.mkdir(parents=True, exist_ok=True)
            temporary = args.output.with_suffix(".html.tmp")
            temporary.write_bytes(result)
            temporary.replace(args.output)
            print(f"Generated {args.output}")
    except Exception as error:
        print(f"MOD GUI generation: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
