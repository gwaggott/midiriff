# SPDX-License-Identifier: GPL-3.0-or-later
"""Focused tests for TTL-driven dropdown generation."""
import sys
import unittest
from pathlib import Path
from html.parser import HTMLParser

from rdflib import Graph

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "cmake"))
from generate_modgui import port_options, render


def graph(properties, minimum=0, maximum=3, default=0, points="", symbol="test"):
    return Graph().parse(format="turtle", data=f'''
        @prefix lv2: <http://lv2plug.in/ns/lv2core#> .
        @prefix rdf: <http://www.w3.org/1999/02/22-rdf-syntax-ns#> .
        @prefix rdfs: <http://www.w3.org/2000/01/rdf-schema#> .
        <https://github.com/gwaggott/midiriff> lv2:port [
          a lv2:InputPort, lv2:ControlPort ;
          lv2:symbol "{symbol}" ;
          lv2:minimum {minimum} ; lv2:maximum {maximum} ;
          lv2:default {default} ;
          lv2:portProperty {properties} ;
          {points}
        ] .
    ''')


class Options(HTMLParser):
    def __init__(self):
        super().__init__()
        self.values = []
        self.label = None

    def handle_starttag(self, tag, attrs):
        if tag == "option":
            self.values.append([int(dict(attrs)["value"]), ""])
            self.label = self.values[-1]

    def handle_data(self, data):
        if self.label is not None:
            self.label[1] += data

    def handle_endtag(self, tag):
        if tag == "option":
            self.label = None


class GeneratorTests(unittest.TestCase):
    def test_integer_range(self):
        for low, high in ((1, 16), (1, 96), (0, 127), (1, 48)):
            with self.subTest(low=low, high=high):
                g = graph("lv2:integer", low, high, low)
                self.assertEqual(port_options(g, "test"),
                                 [(n, str(n)) for n in range(low, high + 1)])

    def test_enumeration_and_escaping(self):
        g = graph("lv2:integer, lv2:enumeration", points='''
            lv2:scalePoint [ rdf:value 3 ; rdfs:label "New & <mode>" ],
                           [ rdf:value 0 ; rdfs:label "Plain" ] ;
        ''')
        template = '<div>{{{cns}}}<select mod-port-symbol="test">@LV2_OPTIONS@</select></div>'
        html = render(g, template)
        self.assertIn("{{{cns}}}", html)
        self.assertIn("New &amp; &lt;mode&gt;", html)
        self.assertNotIn("selected", html)
        parsed = Options()
        parsed.feed(html)
        self.assertEqual(parsed.values, [[0, "Plain"], [3, "New & <mode>"]])

    def test_toggle(self):
        g = graph("lv2:integer, lv2:toggled", maximum=1)
        self.assertEqual(port_options(g, "test"), [(0, "Off"), (1, "On")])
        g = graph("lv2:integer, lv2:toggled", maximum=1,
                  points='lv2:scalePoint [ rdf:value 1 ; rdfs:label "Enabled" ] ;')
        self.assertEqual(port_options(g, "test"), [(0, "Off"), (1, "Enabled")])

    def test_models(self):
        g = graph("lv2:integer, lv2:enumeration", maximum=2, default=1,
                  symbol="model_choice", points='''
            lv2:scalePoint [ rdf:value 2 ; rdfs:label "Lite" ],
                           [ rdf:value 0 ; rdfs:label "Model file" ],
                           [ rdf:value 1 ; rdfs:label "Full" ] ;
        ''')
        self.assertEqual(port_options(g, "model_choice"), [(1, "Full"), (2, "Lite")])
        g = graph("lv2:integer", maximum=0, symbol="model_choice",
                  points='lv2:scalePoint [ rdf:value 0 ; rdfs:label "Model file" ] ;')
        self.assertEqual(port_options(g, "model_choice"), [])

    def test_failures(self):
        with self.assertRaises(ValueError):
            port_options(graph("lv2:integer"), "missing")
        with self.assertRaises(ValueError):
            port_options(graph("lv2:enumeration"), "test")
        with self.assertRaises(ValueError):
            port_options(graph("lv2:connectionOptional"), "test")
        with self.assertRaises(ValueError):
            port_options(graph("lv2:integer", default=4), "test")
        with self.assertRaises(ValueError):
            render(graph("lv2:integer"), '<select mod-port-symbol="test"></select>')
        with self.assertRaises(ValueError):
            port_options(graph("lv2:enumeration", points='''
                lv2:scalePoint [ rdf:value 0 ; rdfs:label "A" ],
                               [ rdf:value 0 ; rdfs:label "B" ] ;
            '''), "test")


if __name__ == "__main__":
    unittest.main()
