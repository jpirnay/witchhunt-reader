#!/usr/bin/env python3
"""The web interface's texts in other languages: src/network/html/texts/<language>.json.

The English text in a page or script is the key of its translation (docs/i18n.md, "The web interface"). This
collects those texts, and keeps and checks the language files against them. scripts/build_html.py makes the files
of the web bundle from it, scripts/web_preview.py the previews.

  python3 scripts/web_texts.py --check              # faults, and how much each language lacks; CI runs it
  python3 scripts/web_texts.py --update german      # add the texts that are new, with empty translations
  python3 scripts/web_texts.py --update estonian --tag et     # start a language
  python3 scripts/web_texts.py --list               # every text, and where it stands
"""

import argparse
import difflib
import glob
import json
import os
import re
import sys
from html.parser import HTMLParser

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
HTML_DIR = os.path.join("src", "network", "html")
TEXTS_DIR = os.path.join(HTML_DIR, "texts")
TRANSLATIONS_DIR = os.path.join("lib", "I18n", "translations")  # the reader's own, whose names and codes we use

# The setup page is in the app image and English only, jszip is a library, and Texts.html.inc defines what is looked for.
NOT_SCANNED = {"WebSetupPage.html", "jszip.min.js", "Texts.html.inc"}
# A table of texts is plain data: every value in it is a text. A page passes them to tl() by the table's name.
TABLES = {"SettingsHelp.js.inc": "SETTINGS_HELP"}
TEXT_ATTRIBUTES = ("title", "placeholder", "aria-label", "alt")  # as translateMarked() in Texts.html.inc
PLURAL_CATEGORIES = ("zero", "one", "two", "few", "many", "other")
VOID_TAGS = {"area", "br", "col", "embed", "hr", "img", "input", "link", "meta", "source", "track", "wbr"}

LINE_COMMENT_RE = re.compile(r"(?m)^[ \t]*//.*$")
INCLUDE_RE = re.compile(r'<!--\s*#include\s+file="([^"]+)"\s*-->')
LITERAL_RE = re.compile(r"""'(?:[^'\\\n]|\\.)*'|"(?:[^"\\\n]|\\.)*"|`(?:[^`\\$]|\\.|\$(?!\{))*`""", re.S)
CALL_RE = re.compile(r"(?<![\w.$])(tln?)\(")
PLACE_RE = re.compile(r"\{\w+\}")
TAG_RE = re.compile(r"<[^>]+>")
ESCAPES = {"n": "\n", "t": "\t", "r": "\r", "\n": ""}


class Text:
    def __init__(self, english: str, where: str, one: str = ""):
        self.english = english
        self.where = [where]
        self.one = one  # the singular of a tln() text, which is filed under its plural

    @property
    def plural(self) -> bool:
        return bool(self.one)


class Collector:
    """Every text the pages and scripts ask a translation for, in the order they stand."""

    def __init__(self):
        self.texts = {}
        self.faults = []

    def add(self, english: str, where: str, one: str = "") -> None:
        if not english:
            self.faults.append(f"{where}: an empty text")
            return
        known = self.texts.get(english)
        if not known:
            self.texts[english] = Text(english, where, one)
        elif known.plural != bool(one):
            self.faults.append(f'{where}: "{english}" is a text of tl() in one place and of tln() in another')
        else:
            known.where.append(where)

    def scan_file(self, path: str, name: str) -> None:
        with open(path, encoding="utf-8") as f:
            source = f.read()
        if name in TABLES:
            self.scan_table(source, name)
            return
        if ".html" in name:
            MarkedParser(self, name).run(source)
        self.scan_script(source, name)

    def scan_table(self, source: str, name: str) -> None:
        """`const TABLE = {...};`, written as JSON."""

        def walk(entries):
            for key, value in entries.items():
                if isinstance(value, dict):
                    walk(value)
                else:
                    self.add(value, f"{name}:{key}")

        source = LINE_COMMENT_RE.sub("", source).strip()
        try:
            walk(json.loads(source.removeprefix(f"const {TABLES[name]} =").removesuffix(";")))
        except ValueError as e:
            self.faults.append(f"{name}: the table has to be JSON, so that its texts can be found: {e}")

    def scan_script(self, source: str, name: str) -> None:
        # Comments may name tl(). Only those that begin a line: "//" and "/*" stand in strings too.
        source = LINE_COMMENT_RE.sub("", source)
        source = re.sub(r"(?m)^[ \t]*/\*[\s\S]*?\*/", lambda m: "\n" * m.group(0).count("\n"), source)
        for call in CALL_RE.finditer(source):
            where = f"{name}:{source.count(chr(10), 0, call.start()) + 1}"
            pos = call.end()
            argument = source[pos : after_argument(source, pos)]
            if call.group(1) == "tl" and any(re.search(rf"\b{table}\b", argument) for table in TABLES.values()):
                continue  # scan_table() has its texts
            if call.group(1) == "tln":
                pos = after_argument(source, pos)
            english, pos = read_literal(source, pos)
            if call.group(1) == "tl":
                if english is None:
                    self.faults.append(f"{where}: tl() needs its text as a literal, so that it can be found")
                else:
                    self.add(english, where)
                continue
            other, pos = read_literal(source, pos + 1) if english is not None else (None, pos)
            if other is None:
                self.faults.append(f"{where}: tln() needs its two texts as literals, so that they can be found")
            else:
                self.add(other, where, one=english)


def after_argument(source: str, pos: int) -> int:
    """Past the comma that ends the argument at `pos`."""
    depth = 0
    while pos < len(source):
        literal = LITERAL_RE.match(source, pos)
        if literal:
            pos = literal.end()
            continue
        c = source[pos]
        if c in "([{":
            depth += 1
        elif c in ")]}":
            depth -= 1
            if depth < 0:
                return pos
        elif c == "," and depth == 0:
            return pos + 1
        pos += 1
    return pos


def read_literal(source: str, pos: int):
    """The string at `pos`, or several joined with +, if it is a whole argument: (text, where it ends). Else None."""
    text = ""
    while True:
        pos += len(source[pos:]) - len(source[pos:].lstrip())
        literal = LITERAL_RE.match(source, pos)
        if not literal:
            return None, pos
        text += re.sub(
            r"\\(?:u\{([0-9a-fA-F]+)\}|u([0-9a-fA-F]{4})|x([0-9a-fA-F]{2})|([\s\S]))",
            lambda m: chr(int(m.group(1) or m.group(2) or m.group(3), 16)) if not m.group(4) else ESCAPES.get(m.group(4), m.group(4)),
            literal.group(0)[1:-1],
        )
        end = re.compile(r"\s*([+,)])").match(source, literal.end())
        if not end:
            return None, literal.end()
        if end.group(1) != "+":
            return text, end.start(1)
        pos = end.end()


class MarkedParser(HTMLParser):
    """The data-tl elements of a page: their text, written as the browser's innerHTML gives it back, and their
    attributes."""

    def __init__(self, collector: Collector, name: str):
        super().__init__(convert_charrefs=True)
        self.collector = collector
        self.name = name
        self.open = None  # [tag, depth, parts, has children, where] of the marked element being read

    def run(self, source: str) -> None:
        self.feed(source)
        self.close()
        if self.open:
            self.collector.faults.append(f"{self.open[4]}: the marked <{self.open[0]}> is not closed")

    def where(self) -> str:
        return f"{self.name}:{self.getpos()[0]}"

    def handle_starttag(self, tag, attrs):
        marked = any(name == "data-tl" for name, _ in attrs)
        if marked:
            for name, value in attrs:
                if name in TEXT_ATTRIBUTES and value:
                    self.collector.add(value, self.where())
        if self.open:
            if marked:
                self.collector.faults.append(f"{self.where()}: a marked element inside a marked one")
            self.open[3] = True
            self.open[2].append("<" + tag + "".join(f' {n}="{escape(v or "", True)}"' for n, v in attrs) + ">")
            if tag == self.open[0] and tag not in VOID_TAGS:
                self.open[1] += 1
        elif marked and tag not in VOID_TAGS:
            self.open = [tag, 1, [], False, self.where()]

    def handle_endtag(self, tag):
        if not self.open:
            return
        if tag == self.open[0]:
            self.open[1] -= 1
            if self.open[1] == 0:
                _, _, parts, children, where = self.open
                self.open = None
                text = "".join(p if isinstance(p, str) else (escape(p[0]) if children else p[0]) for p in parts)
                if re.search(r">\s+<", text):
                    self.collector.faults.append(f"{where}: the page build takes out the space between two tags in it")
                text = re.sub(r"\s+", " ", text).strip()
                if text:
                    self.collector.add(text, where)
                return
        self.open[2].append(f"</{tag}>")

    def handle_data(self, data):
        if self.open:
            self.open[2].append((data,))


def escape(text: str, attribute: bool = False) -> str:
    text = text.replace("&", "&amp;").replace("\u00a0", "&nbsp;")
    return text.replace('"', "&quot;") if attribute else text.replace("<", "&lt;").replace(">", "&gt;")


def collect(root: str = ROOT) -> Collector:
    collector = Collector()
    html = os.path.join(root, HTML_DIR)
    shared = sorted(glob.glob(os.path.join(html, "shared", "*.inc")))
    pages = sorted(glob.glob(os.path.join(html, "*.html")))
    scripts = sorted(glob.glob(os.path.join(html, "js", "*.js")) + glob.glob(os.path.join(html, "js", "*.inc")))
    for path in shared + pages + scripts:
        name = os.path.basename(path)
        if name not in NOT_SCANNED:
            collector.scan_file(path, name)
    for path in pages:
        unmarked_texts(path, collector)
    return collector


class UnmarkedParser(HTMLParser):
    """Texts without a mark on a page that says all of its texts have one (data-tl-page)."""

    def __init__(self, known):
        super().__init__(convert_charrefs=True)
        self.known = known  # the texts that are looked up
        self.stack = []  # (tag, whether its text needs no mark)
        self.found = []
        self.whole_page = False

    def handle_starttag(self, tag, attrs):
        names = dict(attrs)
        self.whole_page = self.whole_page or "data-tl-page" in names
        exempt = bool(self.stack and self.stack[-1][1]) or tag in ("script", "style") or "data-tl" in names
        exempt = exempt or names.get("translate") == "no"
        if not exempt:
            self.found += [names[a] for a in TEXT_ATTRIBUTES if has_words(names.get(a))]
        if tag not in VOID_TAGS:
            self.stack.append((tag, exempt))

    def handle_endtag(self, tag):
        while self.stack and self.stack.pop()[0] != tag:
            pass

    def handle_data(self, data):
        # Texts.html.inc looks up the page's name in a title, "Settings - %%CROSSPOINT%%".
        if self.stack and self.stack[-1][0] == "title" and data.split(" - ")[0].strip() in self.known:
            return
        if not (self.stack and self.stack[-1][1]) and has_words(data):
            self.found.append(" ".join(data.split()))


def has_words(text) -> bool:
    return bool(re.search(r"[A-Za-z]{2}", re.sub(r"%%\w+%%", "", text or "")))


def unmarked_texts(path: str, collector: Collector) -> None:
    def include(match):
        with open(os.path.join(os.path.dirname(path), match.group(1)), encoding="utf-8") as f:
            return f.read()

    with open(path, encoding="utf-8") as f:
        source = f.read()
    for _ in range(8):
        source, count = INCLUDE_RE.subn(include, source)
        if not count:
            break
    parser = UnmarkedParser(collector.texts)
    parser.feed(source)
    parser.close()
    if parser.whole_page:
        for text in parser.found:
            collector.faults.append(f'{os.path.basename(path)}: "{text}" has no data-tl, on a page with data-tl-page')


class Language:
    def __init__(self, name: str, code: str, entries: dict):
        self.name = name  # "chinese_traditional", as the reader's own translation is called
        self.code = code  # "zt", what the reader calls it
        self.tag = entries.get("_tag", "")  # "zh-Hant", what the browser calls it
        self.texts = {k: v for k, v in entries.items() if not k.startswith("_")}


def language_path(root: str, name: str) -> str:
    return os.path.join(root, TEXTS_DIR, f"{name}.json")


def reader_code(root: str, name: str) -> str:
    """The reader's code for a language, from its own translation. "" when it has none."""
    try:
        with open(os.path.join(root, TRANSLATIONS_DIR, f"{name}.yaml"), encoding="utf-8") as f:
            found = re.search(r'(?m)^_language_code:\s*"(\w+)"', f.read())
    except OSError:
        return ""
    return found.group(1).lower() if found else ""


def load(root: str, name: str, faults: list):
    def unique(pairs):
        entries = {}
        for key, value in pairs:
            if key in entries:
                faults.append(f'{name}.json: "{key}" is there twice')
            entries[key] = value
        return entries

    try:
        with open(language_path(root, name), encoding="utf-8") as f:
            entries = json.load(f, object_pairs_hook=unique)
    except ValueError as e:
        faults.append(f"{name}.json: not valid JSON: {e}")
        return None
    code = reader_code(root, name)
    if not code:
        faults.append(f"{name}.json: the reader has no language of that name ({TRANSLATIONS_DIR}/{name}.yaml)")
        return None
    language = Language(name, code, entries)
    if not re.fullmatch(r"[a-z]{2,3}(-[A-Za-z0-9]{2,8})*", language.tag):
        faults.append(f'{name}.json: "_tag" must be the language\'s tag for the browser, such as "zh-Hant"')
    return language


def languages(root: str, faults: list) -> list:
    names = sorted(os.path.basename(p)[: -len(".json")] for p in glob.glob(os.path.join(root, TEXTS_DIR, "*.json")))
    return [language for language in (load(root, name, faults) for name in names) if language]


def is_translated(value) -> bool:
    return bool(value.get("other") if isinstance(value, dict) else value)


def translation_faults(language: Language, texts: dict) -> list:
    """What would show wrong. A text that is missing is no fault: it shows in English."""
    faults = []

    def fault(english, what):
        faults.append(f'{language.name}.json: "{english}": {what}')

    def check_form(english, form, places, optional=frozenset()):
        if not isinstance(form, str):
            return fault(english, "its translation must be a text")
        found = set(PLACE_RE.findall(form))
        for place in sorted(places - found - optional):
            fault(english, f"{place} is missing in the translation")
        for place in sorted(found - places):
            fault(english, f"{place} is not in the English text")
        if sorted(TAG_RE.findall(form)) != sorted(TAG_RE.findall(english)):
            fault(english, "its tags differ from the English text's")
        plain, plain_english = TAG_RE.sub("", form), TAG_RE.sub("", english)
        # Pages put texts into HTML and into attributes as they are.
        for char in '<>&"':
            if char in plain and char not in plain_english:
                fault(english, f"{char} is not allowed in the translation")
        if form != form.strip() and english == english.strip():
            fault(english, "the translation begins or ends with a space")

    for english, value in language.texts.items():
        text = texts.get(english)
        if not text or not is_translated(value):
            continue
        places = set(PLACE_RE.findall(english))
        if not text.plural:
            check_form(english, value, places)
        elif not isinstance(value, dict):
            fault(english, 'it needs a form for each plural category, {"other": ...} at least')
        else:
            for category, form in value.items():
                if category not in PLURAL_CATEGORIES:
                    fault(english, f'"{category}" is no plural category')
                elif not form:
                    fault(english, f'its "{category}" form is empty')
                else:
                    # "one file" may say its number in words.
                    check_form(english, form, places, {"{n}"} if category in ("zero", "one", "two") else frozenset())
    return faults


def check(root: str = ROOT):
    """(the collected texts, the languages, the faults found)."""
    collector = collect(root)
    faults = list(collector.faults)
    found = languages(root, faults)
    for language in found:
        faults += translation_faults(language, collector.texts)
    return collector.texts, found, faults


def script(tag: str, texts: dict) -> str:
    """texts.js, as Texts.html.inc reads it."""
    table = json.dumps({"lang": tag, "texts": texts}, ensure_ascii=False, separators=(",", ":"))
    return f"window.WEB_TEXTS={table};\n"


def language_script(language: Language, texts: dict) -> str:
    """Only what the pages ask for and the language has."""
    return script(language.tag, {k: v for k, v in language.texts.items() if k in texts and is_translated(v)})


def pseudo_script(texts: dict) -> str:
    """A language that puts each text in brackets: one that shows without them asks for no translation."""
    table = {}
    for english, text in texts.items():
        table[english] = {"one": f"[{text.one}]", "other": f"[{english}]"} if text.plural else f"[{english}]"
    return script("en-XA", table)


def update(root: str, name: str, tag: str) -> int:
    path = language_path(root, name)
    faults = []
    if os.path.exists(path):
        language = load(root, name, faults)
    elif not reader_code(root, name):
        faults.append(f"the reader has no language {name}: its name is that of its file in {TRANSLATIONS_DIR}")
        language = None
    else:
        language = Language(name, reader_code(root, name), {"_tag": tag})
        if not tag:
            faults.append('a new language needs --tag, its tag for the browser, such as "zh-Hant"')
    collector = collect(root)
    faults += collector.faults
    if faults:
        print("\n".join(faults), file=sys.stderr)
        return 1

    texts = collector.texts
    unused = {k: v for k, v in language.texts.items() if k not in texts}
    added = [english for english in texts if english not in language.texts]
    entries = {"_tag": tag or language.tag}
    for english, text in texts.items():
        entries[english] = language.texts.get(english, {"other": ""} if text.plural else "")
    entries.update(unused)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(entries, f, ensure_ascii=False, indent=2)
        f.write("\n")

    print(f"{os.path.relpath(path, root)}: {len(added)} new, {len(unused)} no longer used (at the end)")
    translated = [k for k, v in unused.items() if is_translated(v)]
    for english in added:
        for old in difflib.get_close_matches(english, translated, n=1, cutoff=0.8):
            print(f'  "{english}"\n    was perhaps "{old}"\n    with {json.dumps(unused[old], ensure_ascii=False)}')
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--check", action="store_true", help="report faults; exit status 1 when there are any")
    action.add_argument("--update", metavar="LANGUAGE", help="bring a language's file up to the pages' texts")
    action.add_argument("--list", action="store_true", help="print every text and where it stands")
    action.add_argument("--pseudo", action="store_true", help="print texts.js of a made-up language, for the tests")
    parser.add_argument("--tag", default="", help='with --update: the language\'s tag for the browser, e.g. "zh-Hant"')
    parser.add_argument("--root", default=ROOT, help=argparse.SUPPRESS)  # the tests' scratch copies
    args = parser.parse_args()

    if args.update:
        return update(args.root, args.update, args.tag)
    texts, found, faults = check(args.root)
    if args.list:
        for text in texts.values():
            print(f"{', '.join(text.where)}\n    {text.english}")
    elif args.pseudo:
        sys.stdout.write(pseudo_script(texts))
    else:
        for language in found:
            lacking = sum(1 for english in texts if not is_translated(language.texts.get(english, "")))
            unused = sum(1 for english in language.texts if english not in texts)
            print(f"{language.name}: {len(texts) - lacking} of {len(texts)} texts translated, {unused} no longer used")
    for fault in faults:
        print(f"FAULT {fault}", file=sys.stderr)
    return 1 if faults else 0


if __name__ == "__main__":
    sys.exit(main())
