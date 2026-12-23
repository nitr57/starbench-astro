# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the documentation: links, anchors, references from the sources, names, protected text.

Usage: check_docs.py [--root <folder>] [--list] [--entries] [--verbose] <check>

Checks (each is the ctest docs.<check>, see tests/CMakeLists.txt):
  links              relative links and images of the Markdown files lead to files
  anchors            the #fragment of such a link names a heading or anchor of its target
  source_references  documents named in code, build files and texts of the program exist, are named
                     by their files, and have the sections named beside them
  code_references    the pages name files, functions and sources that exist: the lines "Code:" and
                     "Source:", and paths of the repository in backticks; a formula has these lines
  checker            names of other programs, where they and the pages of their bridges are named,
                     and wording that compares with them
  protected_blocks   statements on licences, data, services and consent stand unchanged
  structure          state, first line, title, headings and markers of a page, its entry in an index
  checker_selftest   this program finds what is wrong in tests/docs/fixtures

Problems are printed as "file:line: message", sorted, with their number; the exit status is then 1.
Three tables beside this file say what they need to know: allowances/<area>.tsv the exceptions, each
with its reason, protected/<area>.tsv the protected texts, programs.tsv the names of other programs.
<area> is the folder below docs/ (user, processes, ...), "documents" for the documents directly in
docs/ and at the top of the repository, "code" for everything else. An exception that no longer
applies is a problem as well. Needs Python 3.10 or newer and nothing else.
"""

import argparse
from bisect import bisect_right
from collections import Counter
import fnmatch
import hashlib
import html
import os
from pathlib import Path
import posixpath
import re
import subprocess
import sys
import unicodedata
from urllib.parse import unquote

HERE = Path(__file__).resolve().parent
REPOSITORY = HERE.parents[1]
LEGAL = {"docs/provenance.md", "docs/licensing.md", "docs/data-licences.md", "docs/privacy.md"}
CHANGES = "CHANGELOG.md"

# --- Names and wording (docs.checker) -----------------------------------------------------------

# The list of names is the one of tests/credits_test.cpp. These of them may stand in citations of
# sources; the others nowhere.
CITATION_NAMES = {"pixinsight", "pleiades", "dspx", "pcl::"}
CITATION_DOCUMENTS = LEGAL - {"docs/privacy.md"}
CITATION_FOLDERS = ("docs/processes/", "docs/procedures/", "docs/methods/", "docs/developer/")

# What a text may call a program it does not name. These words are looked at by themselves too, for
# what they say about the others is easily a comparison; "another program" and "other tools" are
# not, for they mostly mean a program that runs beside Starbench, and Starbench's own tools.
OTHERS = (r"\b[Oo]ther (?:[a-z-]+ )?(?:programs|software|implementations|applications)\b"
          r"|\b[Aa]nother implementation\b")
ANOTHER = (r"\b(?:[Oo]ther|[Aa]nother|[Tt]hird-party) (?:(?!external )[a-z-]+ )?"
           r"(?:program|software|implementation|application|tool)s?\b")

# Comparison wording: it counts beside the name of another program only, <P>, or beside "other
# programs" and the like. <L> are small words that may stand between.
LINK = r"(?:(?:the|a|in|with|that of|those of|of) )*"
COMPARATIVES = ("better|worse|faster|slower|quicker|narrower|wider|broader|larger|smaller|bigger"
                "|higher|lower|stronger|weaker|stricter|softer|sharper|harder|finer|coarser|simpler"
                "|safer|gentler|closer|cleaner|brighter|darker|longer|shorter|earlier|later")
COMPARISONS = (
    ("like <program>", r"\b(?:[Uu]n)?[Ll]ike <L><P>"),
    ("as in <program>", r"\b[Aa]s (?:in|with|for) <L><P>"),
    ("as <program> does", r"\b[Aa]s (?:the )?<P>(?: [\w-]+){0,3}? (?:does|do|did)\b"),
    ("similar to <program>",
     r"\b(?:[Ss]imilar|[Ii]dentical|[Ee]qual|[Ee]quivalent|[Cc]omparable) to <L><P>"),
    ("compared with <program>",
     r"\b(?:[Cc]ompar(?:ed|ison|isons|ing)|[Cc]ontrast|[Uu]nlike) (?:with|to) <L><P>"),
    ("differs from <program>", r"\b[Dd]iffer(?:s|ent|ence|ences|ently)? from <L><P>"),
    ("than <program>",
     r"\b(?:[Mm]ore|[Ll]ess|[Ff]ewer|[Rr]ather|[Oo]therwise|\w+er)\b[^\n.;]{0,80}? than <L><P>"),
    ("matches <program>", r"\b[Mm]atch(?:es|ed|ing)? <L><P>"),
    ("the same as <program>", r"\b[Ss]ame (?:[\w-]+ ){0,6}as <L><P>"),
    ("<program>-style", r"<P>-(?:style|like)\b"),
    ("<program> ... faster", rf"<P>(?:'s)?(?: [\w'-]+){{1,6}} (?:{COMPARATIVES})\b"),
)


# --- Files --------------------------------------------------------------------------------------

def listed_files(root):
    """The files of the repository: tracked, and new ones git does not ignore. Without git (a
    source archive, a fixture), what lies in the folder apart from build trees."""
    try:
        output = subprocess.run(
            ["git", "--no-optional-locks", "ls-files", "-z", "--cached", "--others",
             "--exclude-standard"], cwd=root, capture_output=True, check=True).stdout
        names = {name for name in output.decode("utf-8").split("\0") if name}
        if "README.md" in names and "CMakeLists.txt" in names:
            return {name for name in names if (root / name).is_file()}
    except (OSError, subprocess.CalledProcessError):
        pass
    names = set()
    for folder, folders, files in os.walk(root):
        if "CMakeCache.txt" in files:
            folders.clear()
            continue
        folders[:] = [name for name in folders if name not in
                      {".git", ".claude", "__pycache__"} and not name.startswith("build")]
        names.update((Path(folder) / name).relative_to(root).as_posix() for name in files)
    return names


class Repository:
    def __init__(self, root, data, code):
        """The repository in the folder root, with the lists of the checks in data. What the
        checks read from the code comes from the repository code; for a fixture, the real one."""
        self.root = root
        self.files = {name for name in listed_files(root)
                      if not name.startswith("tests/docs/fixtures/")}
        self.folders = {"", "tests/docs/fixtures"}
        for name in self.files:
            while name := posixpath.dirname(name):
                self.folders.add(name)
        self.names_file = code / "tests/credits_test.cpp"
        self.commands_file = code / "engine/src/frames/frame_commands.cpp"
        self.programs_file = code / "tests/docs/programs.tsv"
        self.allowances = read_tables(root, data / "allowances",
                                      ["kind", "check", "file", "text", "until", "reason"])
        self.protected = read_tables(root, data / "protected",
                                     ["id", "class", "file", "compare", "times", "length", "sha256",
                                      "links", "references", "first words", "kind"])
        self.verbose = False
        self.used = set()
        self.entries = []  # what an entry in allowances/ would look like for each problem
        self.texts = {}
        self.codes = {}
        self.pages = {}

    def text(self, name):
        if name not in self.texts:
            self.texts[name] = (self.root / name).read_text(encoding="utf-8")
        return self.texts[name]

    def code(self, name):
        if name not in self.codes:
            self.codes[name] = bare_code(name, self.text(name))
        return self.codes[name]

    def page(self, name):
        if name not in self.pages:
            self.pages[name] = Page(self.text(name))
        return self.pages[name]

    def exempt(self, check, name):
        return any(row["kind"] == "exempt" and row["check"] == check and
                   fnmatch.fnmatchcase(name, row["file"]) for row in self.allowances)

    def markdown(self, check):
        return sorted(name for name in self.files
                      if name.lower().endswith(".md") and not self.exempt(check, name))

    def allowed(self, check, name, text):
        """Whether an entry allows this target, document, section or path in the file."""
        found = False
        for row in self.allowances:
            if [row[key] for key in ("kind", "check", "file", "text")] == ["allow", check, name,
                                                                           text]:
                self.used.add((row["table"], row["line"]))
                found = True
        return found

    def allowed_wording(self, check, name, flow, start, end):
        """Whether an entry allows the wording at this place of the text (Flow). One entry allows
        one place."""
        text = flow.replace("\n", " ")
        for row in self.allowances:
            if [row[key] for key in ("kind", "check", "file")] != ["allow", check, name]:
                continue
            parts = WORDING.fullmatch(row["text"])
            if (parts and (row["table"], row["line"]) not in self.used
                    and text[start:end] == parts[2] and text[:start].endswith(parts[1])
                    and text[end:].startswith(parts[3])):
                self.used.add((row["table"], row["line"]))
                return True
        # Up to three words on each side, of the same sentence.
        before = re.split(r"\n|(?<=[.!?;:]) ", flow[:start])[-1]
        after = re.split(r"\n|(?<=[.!?;:]) ", flow[end:])[0]
        before = re.search(r"(?:[^\s{}]+ ){0,3}[^\s{}]*$", before)[0]
        after = re.match(r"[^\s{}]*(?: [^\s{}]+){0,3}", after)[0]
        wording = f"{before}{{{{{text[start:end]}}}}}{after}"
        self.entries.append("\t".join(["allow", check, name, wording, "-", "<reason>"]))
        return False

    def stale(self, check):
        """Entries of allowances/ that have nothing to allow any more, or are incomplete."""
        problems = []
        for row in self.allowances:
            if row["check"] != check:
                continue
            place = row["table"], row["line"]
            gone = f"allows \"{row['text']}\" in {row['file']}, which is not there"
            wording = check == "checker" and row["kind"] == "allow"
            if row["kind"] not in {"allow", "exempt"} or not row["reason"]:
                problems.append((*place, "an entry is \"allow\" or \"exempt\" and has a reason"))
            elif wording and not WORDING.fullmatch(row["text"]):
                problems.append((*place, "the text of an entry has the wording it allows in {{ }}"))
            elif row["kind"] == "exempt":
                if not any(fnmatch.fnmatchcase(name, row["file"]) for name in self.files):
                    problems.append((*place, f"exempts {row['file']}, which does not exist"))
            elif row["file"] in self.files and self.exempt(check, row["file"]):
                # Not looked for while the whole file is exempt, but the text has to be there.
                text = "".join(WORDING.fullmatch(row["text"]).groups()) if wording else row["text"]
                if text not in Flow(self.text(row["file"])).text.replace("\n", " "):
                    problems.append((*place, gone))
            elif place not in self.used:
                problems.append((*place, gone))
        return problems

    def misplaced(self):
        """Rows of the tables that stand in the file of another area."""
        return [(row["table"], row["line"], f"belongs into {area(row['file'])}.tsv: that is the "
                                            f"table for {row['file']}")
                for row in self.allowances + self.protected
                if Path(row["table"]).stem != area(row["file"])]


# The text of an entry for a wording: words before it, the wording, words after it.
WORDING = re.compile(r"([^{}]*)\{\{([^{}]+)\}\}([^{}]*)")


def area(name):
    """The name of the tables a file has its entries in."""
    folder = re.match(r"docs/(user|processes|procedures|methods|formats|developer)/", name)
    if folder:
        return folder[1]
    return "documents" if re.fullmatch(r"(?:docs/)?[^/]+\.md", name) else "code"


def read_tables(root, folder, columns):
    """The rows of all tables in a folder, each with the name of its table."""
    return [dict(row, table=path.relative_to(root).as_posix())
            for path in sorted(folder.glob("*.tsv")) for row in read_table(path, columns)]


def read_table(path, columns):
    """Rows of a table of tab-separated columns; lines that begin with # are comments."""
    rows = []
    head = None
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line or line.startswith("#"):
            continue
        cells = line.split("\t")
        if head is None:
            head = cells
            if head != columns:
                raise SystemExit(f"{path}:{number}: the columns are {', '.join(columns)}")
            continue
        if len(cells) != len(head):
            raise SystemExit(f"{path}:{number}: {len(cells)} columns instead of {len(head)}")
        rows.append(dict(zip(head, cells), line=number))
    if head is None:
        raise SystemExit(f"{path}: no head line")
    return rows


# --- Markdown -----------------------------------------------------------------------------------

ITEM = re.compile(r"^[ \t]*(?:[-*+]|\d+[.)])[ \t]+(?=\S)")
FENCE = re.compile(r"^[ \t>]*(?:(?:[-*+]|\d+[.)])[ \t]+)?(`{3,}|~{3,})")
HEADING = re.compile(r"^ {0,3}(#{1,6})(?:[ \t]+(.*?))?(?:[ \t]+#+)?[ \t]*$")
DEFINITION = re.compile(r"^ {0,3}\[((?:[^\[\]\\]|\\.)+)\]:[ \t]*(\S*)", re.MULTILINE)
INLINE = re.compile(r"\]\([ \t\n]*(<[^<>\n]*>|(?:[^\s()\\]|\\.|\([^\s()]*\))*)"
                    r"(?:\s+(?:\"(?:[^\"\\]|\\.)*\"|'(?:[^'\\]|\\.)*'|\([^()]*\)))?\s*\)")
# What looks like a link but is none for GitHub: a space in its target.
NO_LINK = re.compile(r"\]\([ \t]*([^\s()<>\"'][^()<>\"'\n]*?[ \t][^()<>\n]*?)[ \t]*\)")
CHARACTER = r"[^\[\]\\]|\\."
BRACKETS = rf"\[(?:{CHARACTER}|\[(?:{CHARACTER}|\[(?:{CHARACTER})*\])*\])*\]"  # up to three deep
REFERENCE = re.compile(rf"(?=\[((?:{CHARACTER}|{BRACKETS})+)\]\[((?:{CHARACTER})*)\])")
SHORTCUT = re.compile(rf"(?<!\])\[((?:{CHARACTER})+)\](?![\[(:])")
FOOTNOTE = re.compile(r"^ {0,3}\[(\^[^\s\[\]]+)\]:", re.MULTILINE)
FILE_AUTOLINK = re.compile(r"<([\w.-]+(?:/[\w.-]+)*\.\w+)(#[^<>\s]*)?>")
ATTRIBUTE = re.compile(r"(?<![\w-])(href|src|srcset)\s*=\s*(?:\"([^\"]*)\"|'([^']*)'|([^\s\"'>]+))",
                       re.IGNORECASE)
TAG = re.compile(r"<\w+\b[^<>]*>", re.DOTALL)
CODE_SPAN = r"(?<![`\\])(?P<ticks>`+)(?!`)(?:(?!\n[ \t]*\n).)+?(?<!`)(?P=ticks)(?!`)"
COMMENT = r"<!--.*?-->"
EXTERNAL = re.compile(r"^[A-Za-z][A-Za-z0-9+.-]*:")


def blank(text):
    return re.sub(r"[^\n]", " ", text)


def slug(heading):
    """The anchor GitHub gives a heading: its text without markup, in lower case, only letters,
    marks, decimal digits, "_", "-" and spaces kept, each space turned into "-"."""
    parts = re.split(r"(`+)(.+?)\1", heading)
    text = ""
    for index in range(0, len(parts), 3):
        plain = re.sub(r"!?\[([^\[\]]*)\](?:\([^()]*\)|\[[^\[\]]*\])?", r"\1", parts[index])
        plain = re.sub(r"</?\w[^<>]*>", "", plain)
        plain = re.sub(r"(?<!\w)(_+)(?=\S)(.+?)(?<=\S)\1(?!\w)", r"\2", plain)
        text += html.unescape(plain)
        if index + 2 < len(parts):
            text += parts[index + 2]
    kept = (c for c in text.strip().lower()
            if c in " -" or unicodedata.category(c)[0] in "LM"
            or unicodedata.category(c) in {"Nd", "Pc"})
    return "".join(kept).replace(" ", "-")


def label(text):
    return " ".join(text.split()).casefold()


class Page:
    """Headings, anchors and links of a Markdown page."""

    def __init__(self, text):
        self.text = text
        lines = text.split("\n")
        fence = None
        visible = []
        item = -1  # where the text of the list item begins that a line may belong to
        empty = True  # after an empty line or indented code
        for line in lines:  # code blocks away, fenced and indented ones
            mark = FENCE.match(line)
            indent = len(line) - len(line.lstrip())
            if not fence and line.strip():
                if empty and indent >= max(item, 0) + 4:
                    visible.append(blank(line))
                    continue
                if entry := ITEM.match(line):
                    item = entry.end()
                elif empty and indent < item:
                    item = -1
                empty = False
            elif not fence:
                empty = True
            if fence:
                closes = mark and mark[1].startswith(fence) and not line[mark.end():].strip()
                fence = None if closes else fence
                visible.append(blank(line))
            elif mark and "`" not in line[mark.end():]:
                fence = mark[1]
                visible.append(blank(line))
            else:
                visible.append(line)
        self.visible = "\n".join(visible)
        # The text a reader sees: no code blocks and no comments. Whichever begins first counts, a
        # code span (which ends within its paragraph) or a comment.
        self.read = re.sub(rf"{CODE_SPAN}|{COMMENT}", lambda m: m[0] if m["ticks"] else blank(m[0]),
                           self.visible, flags=re.DOTALL)
        visible = self.read.split("\n")
        self.headings = []  # (line, level, text)
        for number, line in enumerate(visible, 1):
            if heading := HEADING.match(line):
                self.headings.append((number, len(heading[1]), heading[2] or ""))
            elif re.fullmatch(r" {0,3}(=+|-{2,})[ \t]*", line) and number > 1:
                above = visible[number - 2]
                if above.strip() and not re.match(r"\s*([-*+>#|]|\d+[.)]|\[[^\]]+\]:)", above):
                    self.headings.append((number - 1, 1 if "=" in line else 2, above.strip()))
        self.anchors = set()
        seen = Counter()
        for _, _, heading in self.headings:
            name = slug(heading)
            self.anchors.add(name if not seen[name] else f"{name}-{seen[name]}")
            seen[name] += 1
        body = re.sub(CODE_SPAN, lambda m: blank(m[0]), self.read, flags=re.DOTALL)
        for tag in TAG.finditer(body):
            self.anchors.update(re.findall(r"\b(?:id|name)=\"([^\"]+)\"", tag[0]))
        self.body = body  # without code spans too

    def line(self, offset):
        return self.text.count("\n", 0, offset) + 1

    def section_lines(self, title):
        """Lines in sections with this heading, deeper sections included."""
        lines = set()
        end = self.text.count("\n") + 2
        for index, (start, level, heading) in enumerate(self.headings):
            if heading.strip() == title:
                stop = next((n for n, l, _ in self.headings[index + 1:] if l <= level), end)
                lines.update(range(start, stop))
        return lines

    def links(self):
        """([(line, target)], [(line, message)]): every link, and what is wrong with references."""
        targets = []
        problems = []
        definitions = {}
        body = self.body
        notes = {label(match[1]) for match in FOOTNOTE.finditer(body)}
        body = FOOTNOTE.sub(lambda m: blank(m[0]), body)
        for match in DEFINITION.finditer(body):
            line = self.line(match.start())
            name = label(match[1])
            if name in definitions:
                problems.append((line, f"[{match[1]}] is defined twice"))
            definitions.setdefault(name, [line, match[1], False])
            targets.append((line, match[2]))
            end = body.find("\n", match.start())
            end = len(body) if end < 0 else end
            body = body[:match.start()] + blank(body[match.start():end]) + body[end:]
        for match in INLINE.finditer(body):
            targets.append((self.line(match.start()), match[1]))
        for match in NO_LINK.finditer(body):
            if not INLINE.match(body, match.start()):
                problems.append((self.line(match.start()),
                                 f"({match[1]}) is no link: a target with a space stands in < >"))
        for match in REFERENCE.finditer(body):
            name = label(match[2] or match[1])
            if name in definitions:
                definitions[name][2] = True
            else:
                problems.append((self.line(match.start()),
                                 f"[{match[2] or match[1]}] has no definition"))
        for match in SHORTCUT.finditer(body):
            if label(match[1]) in definitions:
                definitions[label(match[1])][2] = True
            elif match[1].startswith("^") and label(match[1]) not in notes:
                problems.append((self.line(match.start()), f"[{match[1]}] has no footnote"))
        for line, name, used in definitions.values():
            if not used:
                problems.append((line, f"the definition [{name}] is not used"))
        for match in FILE_AUTOLINK.finditer(body):
            targets.append((self.line(match.start()), match[1] + (match[2] or "")))
        for tag in TAG.finditer(body):
            for match in ATTRIBUTE.finditer(tag[0]):
                line = self.line(tag.start() + match.start())
                value = next(group for group in match.groups()[1:] if group is not None)
                if match[1].lower() == "srcset":  # pictures with a width or density behind each
                    targets += [(line, part.split()[0]) for part in value.split(",")
                                if part.strip()]
                else:
                    targets.append((line, value))
        return ([(line, target[1:-1] if target.startswith("<") else target)
                 for line, target in targets], problems)


class Flow:
    """A text as one line per paragraph, list item and table row, with single spaces and without the
    marks of a quotation, so that its wrapping does not matter; and where each place of it was."""

    BREAK = re.compile(r"[ \t]*\n(?:[ \t]*\n|[ \t]*(?:(?:[-*+]|\d+[.)])[ \t]|\||#))")

    def __init__(self, text):
        text = re.sub(r"^[ \t]*(?:>[ \t]?)+", lambda m: " " * len(m[0]), text, flags=re.MULTILINE)
        parts = []
        self.starts = []  # of each word in the flow
        self.places = []  # and in the text
        length = 0
        end = 0
        for word in re.finditer(r"\S+", text):
            if parts:
                parts.append("\n" if self.BREAK.match(text, end) else " ")
                length += 1
            self.starts.append(length)
            self.places.append(word.start())
            parts.append(word[0])
            length += len(word[0])
            end = word.end()
        self.text = "".join(parts)

    def place(self, offset):
        index = bisect_right(self.starts, offset) - 1
        return self.places[index] + offset - self.starts[index]


def resolve(page, target):
    """(path from the root of the repository, fragment) of a relative link."""
    path, _, fragment = target.partition("#")
    path = unquote(path)
    if path.startswith("/"):
        path = path.lstrip("/")
    elif path:
        path = posixpath.join(posixpath.dirname(page), path)
    else:
        path = page
    path = posixpath.normpath(path)
    return "" if path == "." else path, unquote(fragment)


# --- The checks ---------------------------------------------------------------------------------

def check_links(repository):
    problems = []
    for name in repository.markdown("links"):
        targets, wrong = repository.page(name).links()
        problems += [(name, line, message) for line, message in wrong
                     if not repository.allowed("links", name, message)]
        for line, target in targets:
            if not target or re.fullmatch(r"(?:https?:/*|mailto:)", target):
                message = "a link without a target" + (f" ({target})" if target else "")
            elif EXTERNAL.match(target) or target.startswith(("#", "//")):
                continue
            else:
                path, _ = resolve(name, target)
                if path in repository.files or path in repository.folders:
                    continue
                message = f"{target}: there is no file {path}"
            if not repository.allowed("links", name, target or message):
                problems.append((name, line, message))
    return problems + repository.stale("links"), []


def check_anchors(repository):
    problems = []
    for name in repository.markdown("anchors"):
        for line, target in repository.page(name).links()[0]:
            if "#" not in target or EXTERNAL.match(target) or target.startswith("//"):
                continue
            path, fragment = resolve(name, target)
            if path not in repository.files:
                continue  # docs.links reports it
            if path.lower().endswith(".md"):
                right = fragment in repository.page(path).anchors
            else:
                right = re.fullmatch(r"L\d+(?:-L\d+)?", fragment)
            if not right and not repository.allowed("anchors", name, target):
                problems.append((name, line, f"{target}: {path} has no heading or anchor "
                                             f"\"{fragment}\""))
    return problems + repository.stale("anchors"), []


DOCUMENT = re.compile(r"(?<![\w/.<>*-])((?:\$\{\w+\}/|:?/)?)"
                      r"((?:[\w.-]+/)*[\w-][\w.-]*\.md\b|docs/[\w-]+(?:[/.][\w-]+)*)")
QUOTED = r"[\"“]([^\"”]{2,90})[\"”]"
# What follows a document: "A", section "A", (section "A", "B"), (sections "A" and "B"), ("A", B),
# (A), ", section A", ", a)", under "A", #a. And what stands before it: "A" in, the A section of.
SECTION = re.compile(rf"[)`]*(?:,?\s*\(?(?:(?:sections?|under)\s+)?{QUOTED}"
                     rf"(?:(?:,?\s+and|,)\s+{QUOTED}|,\s+([A-Z][\w ]{{1,60}})\))?"
                     r"|,\s+section\s+([\w ]{2,60})|\s*\(([A-Z][^()]{2,60})\)"
                     r"|,\s+([\w ]{2,60})\)|(#[\w-]+))")
SECTION_BEFORE = re.compile(rf"(?:{QUOTED}|\bthe\s+([\w -]{{2,60}}?)\s+section)"
                            r"\s+(?:in|of)\s+[(`]*$")
COMMENT_MARK = re.compile(r"\n[ \t]*(?:///?|\*|#|--)?[ \t]*")


def source_references(repository):
    """(file, line, document as written, path or None, [section]) of every mention."""
    by_name = {}
    for name in repository.files:
        by_name.setdefault(posixpath.basename(name), []).append(name)
    for name in sorted(repository.files):
        if name.lower().endswith(".md") or repository.exempt("source_references", name):
            continue
        try:
            text = repository.text(name)
        except UnicodeDecodeError:
            continue  # pictures, fonts
        for match in DOCUMENT.finditer(text):
            written = match[2]
            here = posixpath.dirname(name)
            tried = [written, posixpath.normpath(posixpath.join(here, written))]
            if "/" not in written:  # a bare name such as "architecture.md" or "LICENSE.md"
                tried += ["docs/" + written, *sorted(by_name.get(written, []))]
            path = next((p for p in tried if p in repository.files or p in repository.folders),
                        None)
            # Within a text of the program, quotes stand behind a backslash.
            before, after = (COMMENT_MARK.sub(" ", part).replace('\\"', '"') for part in
                             (text[max(0, match.start() - 200):match.start()],
                              text[match.end():match.end() + 200]))
            section = SECTION.match(after) or SECTION_BEFORE.search(before)
            yield (name, text.count("\n", 0, match.start()) + 1, written, path,
                   [group for group in section.groups() if group] if section else [])


# A document of this repository named without its file, over the end of a line of a comment or text
# too. Of the README of another program a text says "its README"; "the documentation" can mean any.
UNNAMED = re.compile(r"\b[Tt]he(?:\s|//+|[*#\"])+(README\b(?![.-]\w)|architecture(?:\s|//+|[*#\"])+"
                     r"(?:document|page)\b)")


def unnamed_documents(repository):
    """(file, line, words) for each document that is named without its file."""
    for name in sorted(repository.files):
        if name.lower().endswith(".md") or repository.exempt("source_references", name):
            continue
        try:
            text = repository.text(name)
        except UnicodeDecodeError:
            continue
        for match in UNNAMED.finditer(text):
            words = "the " + " ".join(re.findall(r"\w+", match[1]))
            yield name, text.count("\n", 0, match.start()) + 1, words


# Comments name sections of this document by the headings it had before its text was distributed;
# the table under this heading says where each went.
FORMER = "docs/architecture.md"
FORMER_HEADING = "Former sections and their new pages"


def former_sections(repository):
    """The names in the first column of the table, a note in brackets behind them left out."""
    page = repository.page(FORMER)
    lines = page.section_lines(FORMER_HEADING)
    rows = [row[1] for number, line in enumerate(page.visible.split("\n"), 1)
            if number in lines and (row := re.match(r"\|\s*([^|]+?)\s*\|", line))]
    return {label(re.sub(r" \([^()]*\)$", "", row).strip("`")) for row in rows[2:]}


def check_source_references(repository):
    problems = []
    found = list(source_references(repository))
    former = former_sections(repository) if FORMER in repository.files else set()
    for name, line, written, path, sections in found:
        if path is None and not repository.allowed("source_references", name, written):
            problems.append((name, line, f"names {written}, which does not exist"))
        if not path or not path.startswith("docs/") or not path.endswith(".md"):
            continue  # what stands behind the name of another file is mostly no section
        for section in sections:
            if path != FORMER:
                right = slug(section) in repository.page(path).anchors
                message = f"names the section \"{section}\", which {path} does not have"
            else:
                right = (section[1:] in map(slug, former) if section.startswith("#")
                         else label(section) in former)
                message = (f"names the section \"{section}\" of {FORMER}, which its table of "
                           "former sections does not have")
            if not right and not repository.allowed("source_references", name, section):
                problems.append((name, line, message))
    for name, line, words in unnamed_documents(repository):
        if not repository.allowed("source_references", name, words):
            problems.append((name, line, f"names \"{words}\" without its file, so that no check "
                                         "can follow it"))
    named = sum(1 for reference in found if reference[4])
    notes = [f"{len(found)} references in {len({r[0] for r in found})} files, {named} of them "
             "to a section (--list shows them)"]
    return problems + repository.stale("source_references"), notes


def restricted_names(path):
    """The names of tests/credits_test.cpp, so that both tests hold to one list."""
    match = re.search(r"\brestricted_names\[\]\s*=\s*\{([^{}]*)\}",
                      path.read_text(encoding="utf-8"))
    names = re.findall(r"\"([^\"]+)\"", match[1]) if match else []
    if not names or CITATION_NAMES - set(names):
        raise SystemExit(f"{path}: restricted_names is not there or lacks one of "
                         f"{', '.join(sorted(CITATION_NAMES))}")
    return names


def program_names(path, restricted):
    """({class: [(name, spelling)]}, [word]), from programs.tsv: the spellings as patterns, of which
    each counts in any case and one with "=" before it as it is written, and in small letters what a
    text has to hold for one of them or a program without a name."""
    rows = read_table(path, ["name", "spellings", "class"])
    found = {"restricted": [], "started": [], "other": []}
    words = ["other", "third-party"]
    for row in rows:
        if row["class"] not in found:
            raise SystemExit(f"{path}:{row['line']}: the class is one of {', '.join(found)}")
        for spelling in [row["name"], *(s for s in row["spellings"].split("; ") if s != "-")]:
            exact = spelling.startswith("=")
            words.append(spelling.removeprefix("=").lower())
            text = re.escape(spelling.removeprefix("=")).replace(r"\ ", " ")
            pattern = rf"(?<![A-Za-z0-9])(?:{text if exact else f'(?i:{text})'})(?![A-Za-z0-9])"
            found[row["class"]].append((row["name"], pattern))
    named = {label(row["name"]) for row in rows if row["class"] == "restricted"}
    if named != {label(name) for name in restricted}:
        raise SystemExit(f"{path}: the names of the class restricted are not those of "
                         f"restricted_names in tests/credits_test.cpp: "
                         f"{', '.join(sorted(named ^ {label(name) for name in restricted}))}")
    return found, words


# A credit of tests/credits_test.cpp, its literals joined: "Method: <work> of <program>, <author>",
# with its licence in brackets. A credit for data names a file or a map, not a program.
CREDIT = re.compile(r"\"(?:Method|Idea|Defaults|Code)[^:\"]*: ([^\",]+), [^\"]*\([A-Z]")
# The address of a repository, whose name is that of a program.
FORGE = re.compile(r"\bhttps://(?:github|gitlab)\.com/([\w.-]+/[\w.-]*\w)")


def credited(text):
    """What the credits in this C++ code name, each once: "<work> of <program>"."""
    return sorted(set(CREDIT.findall(re.sub(r"\"\s*\"", "", text))))


def known_address(repository, spellings):
    """Whether "<owner>/<name>" of an address holds a name of programs.tsv, in letters and digits.
    Names of two letters say too little."""
    def plain(text):
        return re.sub(r"[^a-z0-9]", "", text.lower())
    return any(len(plain(word)) > 2 and plain(word) in plain(repository) for word in spellings)


# Where a program that Starbench does not start may be named under "Sources" only, and on a page for
# users not at all. The other folders name libraries and formats of files too often for a rule.
PLACED = ("docs/user/", "docs/processes/", "docs/methods/")
# The pages that may link to the page of a bridge anywhere, besides those of the bridges and those
# for developers; the others do it under "See also" and in the line "Used by:".
BRIDGE_INDEXES = {"docs/processes/README.md", "docs/user/README.md", "docs/user/external-tools.md",
                  "docs/architecture.md"}
FLOW_LINK = re.compile(r"\[([^\[\]]*)\]\(([^()\s]+)\)")


def check_places(repository, name, flow, programs, bridges):
    """{(first, last character): message} for programs and links to bridges in a wrong place."""
    page = repository.page(name)
    found = {}
    if name.startswith(PLACED):
        free = generated_lines(page)
        if not name.startswith("docs/user/"):
            free |= page.section_lines("Sources")
        for program, pattern in programs:
            for match in re.finditer(pattern, flow.text):
                if page.line(flow.place(match.start())) not in free:
                    found[match.span()] = (f"\"{program}\" is an outside program: it is named "
                                           "under \"Sources\" only, and never on a page for users")
    if name.startswith("docs/developer/") or name in BRIDGE_INDEXES or name in bridges:
        return found
    also = page.section_lines("See also")
    for match in FLOW_LINK.finditer(flow.text):
        title = bridges.get(resolve(name, match[2])[0])
        if title and match[1] != title:
            found[match.span()] = f"the link to a bridge is not its title, \"{title}\""
        elif title and page.line(flow.place(match.start())) not in also and not (
                flow.text[flow.text.rfind("\n", 0, match.start()) + 1:].startswith("Used by: ")):
            found[match.span()] = (f"\"{title}\" is the page of a bridge: it is linked under \"See "
                                   "also\" and in \"Used by:\" only")
    return found


def check_checker(repository):
    problems = []
    restricted = restricted_names(repository.names_file)
    classes, words = program_names(repository.programs_file, restricted)
    variants = classes["restricted"]
    programs = [pattern for rows in classes.values() for _, pattern in rows]
    bridges = {name: next((text for _, level, text in repository.page(name).headings
                           if level == 1), "")
               for name in repository.markdown("structure")
               if name.startswith("docs/processes/") and is_bridge(repository.page(name))}
    problems += [("tests/credits_test.cpp", 1, f"credits \"{work}\", of which tests/docs/"
                  "programs.tsv has no name")
                 for work in credited(repository.names_file.read_text(encoding="utf-8"))
                 if not any(re.search(pattern, work) for pattern in programs)]
    # A name of the list counts within a word or an address too, another spelling as a word.
    names = [(name, re.compile(re.escape(name), re.IGNORECASE)) for name in restricted]
    names += [(name.lower(), re.compile(pattern)) for name, pattern in variants]
    program = (r"[\"“*_`\[(]*(?:" + "|".join([*sorted(programs, key=len, reverse=True), ANOTHER])
               + r")[\"”*_`\])]*(?:(?<=\])[(\[][^()\[\]\s]*[)\]])?")
    comparisons = [(name, re.compile(pattern.replace("<L>", LINK).replace("<P>", program)))
                   for name, pattern in COMPARISONS]
    for name in repository.markdown("checker"):
        page = repository.page(name)
        flow = Flow(page.text)
        sources = set()
        if name.startswith(CITATION_FOLDERS) and posixpath.basename(name) != "README.md":
            sources = page.section_lines("Sources")
        found = {}  # (first, last character): message
        seen = set()  # a name counts once in an address
        for word, pattern in names:
            if word in CITATION_NAMES and name in CITATION_DOCUMENTS:
                continue
            for match in pattern.finditer(flow.text):
                if word not in CITATION_NAMES:
                    message = f"\"{word}\" is not named in the documentation"
                elif page.line(flow.place(match.start())) not in sources:
                    message = (f"\"{word}\" stands in citations only (a section \"Sources\" of a "
                               "process, procedure, method or developer page, docs/provenance.md, "
                               "docs/licensing.md or docs/data-licences.md)")
                else:
                    continue
                piece = flow.text.rfind(" ", 0, match.start()), word
                if piece not in seen:
                    found[match.span()] = message
                seen.add(piece)
        checked = (name == "README.md" or name.startswith("docs/")) and name not in LEGAL
        if checked:
            problems += [(name, page.line(match.start()), f"{match[0]}: tests/docs/programs.tsv "
                          "has no name of this program")
                         for match in FORGE.finditer(page.read)
                         if not known_address(match[1], words[2:])]
        if checked or name == CHANGES:
            # Of the list of changes its topmost version only: older entries are not edited.
            versions = [match.start() for match in re.finditer(r"^## ", flow.text, re.MULTILINE)]
            text = (flow.text[:versions[1]] if name == CHANGES and len(versions) > 1
                    else flow.text)
            compared = []
            for paragraph in re.finditer(r"[^\n]+", text):
                if not any(word in paragraph[0].lower() for word in words):
                    continue  # most: the patterns are slow
                for kind, pattern in comparisons:
                    for match in pattern.finditer(text, *paragraph.span()):
                        start, end = match.span()
                        if not any(a < end and start < b for a, b in compared):
                            compared.append((start, end))
                            found[start, end] = (f"\"{match[0]}\" ({kind}) may compare with "
                                                 "another program")
            for match in re.finditer(OTHERS, text):
                if not any(a < match.end() and match.start() < b for a, b in compared):
                    found[match.span()] = f"\"{match[0]}\" may compare with another program"
        if checked:
            taken = list(found)
            for (start, end), message in check_places(repository, name, flow, classes["other"],
                                                      bridges).items():
                if not any(a < end and start < b for a, b in taken):
                    found[start, end] = message
                    taken.append((start, end))
        for (start, end), message in sorted(found.items()):
            if not repository.allowed_wording("checker", name, flow.text, start, end):
                problems.append((name, page.line(flow.place(start)), message))
    return problems + repository.stale("checker"), []


# A formula between dollar signs, and in it a backslash before anything but a letter. Markdown reads
# such a pair as an escaped character and can take the backslash away before the formula is drawn.
FENCE_OR_SPAN = re.compile(r"^[ \t]*(```|~~~).*?^[ \t]*\1[ \t]*$|`[^`\n]*`",
                           re.MULTILINE | re.DOTALL)
FORMULA = re.compile(r"\$\$(.+?)\$\$|(?<![$\\])\$(?!\$)([^$\n]+?)\$", re.DOTALL)
FORMULA_PROBLEM = re.compile(r"\\(?:[^A-Za-z\s]|operatorname(?![A-Za-z]))")


def formula_problems(text):
    """Escapes Markdown can change and commands GitHub rejects in formulas."""
    plain = FENCE_OR_SPAN.sub(lambda found: re.sub(r"[^\n]", " ", found[0]), text)
    problems = []
    for formula in FORMULA.finditer(plain):
        for found in FORMULA_PROBLEM.finditer(formula[0]):
            line = plain.count("\n", 0, formula.start() + found.start()) + 1
            if found[0] == r"\operatorname":
                problems.append((line, r"GitHub rejects \operatorname in formulas. Use \mathrm"))
            else:
                problems.append((line, f"the formula has {found[0]}, which Markdown can change; "
                                       "use a command made of letters"))
    return problems


# --- What the pages say about the code (docs.code_references) ------------------------------------

# A path of this repository; {h,cpp} and * stand for several files.
PATH = r"(?:engine|app|cli|python|tests|docs|packaging|data|cmake|\.github)/[\w./{},*+-]*"
PATH_IN_CODE = re.compile(rf"(?<![\w./<>*$}}{{@-])({PATH})(<)?")
PATH_IN_TEXT = re.compile(r"(?<![\w./<>*$}{@-])(?<!\]\()(docs/[\w./-]+\.[a-z]+)\b")
# From "Code:" at the start of a line to the end of its paragraph or the line on its source.
ORIGIN = r"(?:Source:|Starbench's (?:choice|derivation)(?: for [^:\n]+)?:)"
CODE_LINE = re.compile(rf"^[ \t>]*(?:[-*+][ \t]+)?"
                       rf"(Code:(?:(?!\n[ \t]*(?:\n|Code:|{ORIGIN})).)*)",
                       re.MULTILINE | re.DOTALL)
ORIGIN_LINE = re.compile(rf"^[ \t>]*(?:[-*+][ \t]+)?{ORIGIN}", re.MULTILINE)
# What is said behind "Starbench's choice:" or "derivation:", to the end of its paragraph.
REASON = re.compile(rf"(Starbench's (?:choice|derivation)(?: for [^:\n]+)?:)"
                    rf"((?:(?!\n[ \t]*(?:\n|Code:|{ORIGIN})).)*)", re.DOTALL)
DISPLAYED = re.compile(r"\$\$(.+?)\$\$", re.DOTALL)
SOURCE_LINE = re.compile(r"^[ \t>]*(?:[-*+][ \t]+)?Source:(.*)$", re.MULTILINE)
SOURCE_ITEM = re.compile(r"^[ \t]*[-*+][ \t]+\[(S\d+)\]", re.MULTILINE)
SOURCE_USE = re.compile(r"\[(S\d+)\](?![(\[])")


def files_of(repository, written):
    """The files or folders a path names, with every {a,b} and * in it."""
    paths = [written.rstrip("/")]
    while braces := re.search(r"\{([^{}]*)\}", paths[0]):
        paths = [path.replace(braces[0], part, 1)
                 for path in paths for part in braces[1].split(",")]
    found = []
    for path in paths:
        here = [name for name in repository.files | repository.folders
                if fnmatch.fnmatchcase(name, path)] if "*" in path else (
            [path] if path in repository.files or path in repository.folders else [])
        if not here:
            return []
        found += here
    return found


# Comments and literals of the two kinds of languages the lines "Code:" name: C++ and GLSL, with raw
# strings and with "'" between digits; and Python. Whichever begins first counts.
IN_C = re.compile(r"R\"(?P<mark>[^()\s\\]{0,16})\(.*?\)(?P=mark)\"|\"(?:[^\"\\\n]|\\.)*\""
                  r"|(?<![0-9A-Fa-f])'(?:[^'\\\n]|\\.)+'|//(?:[^\n\\]|\\.)*|/\*.*?\*/", re.DOTALL)
IN_PYTHON = re.compile(r"\"\"\".*?\"\"\"|'''.*?'''|\"(?:[^\"\\\n]|\\.)*\"|'(?:[^'\\\n]|\\.)*'"
                       r"|#[^\n]*", re.DOTALL)
WITHOUT = {".cpp": IN_C, ".h": IN_C, ".mm": IN_C, ".comp": IN_C, ".glsl": IN_C, ".py": IN_PYTHON}


def bare_code(name, text):
    """The words of a source file outside its comments and strings; of another file, all of them."""
    pattern = WITHOUT.get(posixpath.splitext(name)[1])
    return set(re.findall(r"\w+", pattern.sub(" ", text) if pattern else text))


def check_code_lines(repository, page):
    """(line, message) for the lines "Code:": a file, and the functions or types in it."""
    problems = []
    for match in CODE_LINE.finditer(page.body):
        line = page.line(match.start(1))
        text = page.read[match.start(1):match.end(1)]
        spans = [span[0].strip("` ") for span in re.finditer(CODE_SPAN, text, re.DOTALL)]
        files = None
        named = True
        if not re.match(rf"Code:\s+`{PATH}`", text):
            problems.append((line, "\"Code:\" is followed by a file of the repository in "
                                   "backticks"))
            continue
        for span in spans:
            if re.fullmatch(PATH, span):
                if not named:
                    problems.append((line, f"\"Code:\" names no function or type of {written}"))
                files, written, named = files_of(repository, span), span, False
                if not files:
                    problems.append((line, f"\"Code:\" names {span}, which does not exist"))
                continue
            named = True
            words = re.findall(r"\w+", re.sub(r"\(.*", "", span, flags=re.DOTALL))
            codes = [repository.code(name) for name in files if name in repository.files]
            if codes and not (words and any(code.issuperset(words) for code in codes)):
                problems.append((line, f"\"Code:\" names {span}, which the code of {written} does "
                                       "not have"))
        if not named:
            problems.append((line, f"\"Code:\" names no function or type of {written}"))
    return problems


def check_formulas(repository, name, page):
    """(line, message) for displayed formulas without the lines "Code:" and on their origin, and for
    an origin without words. Formulas may share the lines under the last of them, so what is asked
    is that both follow before the next heading."""
    problems = []
    lines = [0] + [match.end() for match in re.finditer("\n", page.body)]
    for match in DISPLAYED.finditer(page.body):
        line = page.line(match.start())
        stop = next((lines[n - 1] for n, _, _ in page.headings if n > line), len(page.body))
        lacks = [what for what, pattern in (("\"Code:\"", CODE_LINE),
                                            ("on its source or reason", ORIGIN_LINE))
                 if not pattern.search(page.body, match.end(), stop)]
        formula = " ".join(match[1].split())
        if lacks and not repository.allowed("code_references", name, formula):
            problems.append((line, f"no line {' and none '.join(lacks)} follows the formula "
                                   f"{formula}"))
    problems += [(page.line(match.start()), f"\"{match[1]}\" is followed by nothing")
                 for match in REASON.finditer(page.body)
                 if not re.search(r"\w", page.read[match.start(2):match.end(2)])]
    return problems


def check_sources(page):
    """(line, message) for the numbered sources: those used and those listed are the same."""
    problems = []
    lines = page.section_lines("Sources")
    listed = {}
    items = set()
    for match in SOURCE_ITEM.finditer(page.body):
        line = page.line(match.start(1))
        if line in lines:
            items.add(match.start(1) - 1)
            if match[1] in listed:
                problems.append((line, f"the source [{match[1]}] is listed twice"))
            listed.setdefault(match[1], line)
    used = {}
    for match in SOURCE_USE.finditer(page.body):
        if match.start() not in items:
            used.setdefault(match[1], page.line(match.start()))
    problems += [(line, f"[{name}] is not listed under \"Sources\"") for name, line in used.items()
                 if name not in listed]
    problems += [(line, f"the source [{name}] is not used on the page")
                 for name, line in listed.items() if name not in used]
    problems += [(page.line(match.start(1)), "\"Source:\" names no source such as [S1]")
                 for match in SOURCE_LINE.finditer(page.body) if not SOURCE_USE.search(match[1])]
    return problems


def check_code_references(repository):
    problems = []
    count = 0
    for name in repository.markdown("code_references"):
        page = repository.page(name)
        count += len(CODE_LINE.findall(page.body))
        found = check_code_lines(repository, page) + check_sources(page)
        if name.startswith("docs/"):
            found += check_formulas(repository, name, page)
        code_lines = {line for match in CODE_LINE.finditer(page.body)
                      for line in range(page.line(match.start(1)), page.line(match.end(1)) + 1)}
        paths = [(span.start() + match.start(1), match) for span in
                 re.finditer(CODE_SPAN, page.read, re.DOTALL)
                 for match in PATH_IN_CODE.finditer(span[0])]
        paths += [(match.start(1), match) for match in PATH_IN_TEXT.finditer(page.body)]
        for start, match in paths:
            written = match[1].rstrip(".,")
            cut = match.re is PATH_IN_CODE and match[2] and not written.endswith("/")
            if cut or page.line(start) in code_lines or files_of(repository, written):
                continue
            if not repository.allowed("code_references", name, written):
                found.append((page.line(start), f"names {written}, which does not exist"))
        problems += [(name, line, message) for line, message in found]
    return (problems + repository.stale("code_references"),
            [f"{count} lines \"Code:\" checked"])


LINK_TARGET = re.compile(r"\]\((?![A-Za-z][A-Za-z0-9+.-]*:)([^()\s]*)\)")


# Where a text came from in the documentation overhaul; the marks go when a page is written.
ORIGIN_MARK = re.compile(r"<!-- (?:MOVED|MOVED AND REWORDED|LINK DEFINITIONS) FROM "
                         r"(?:README\.md|docs/[\w-]+\.md) \d[^\n]* -->")


def digest(text):
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def flat(text):
    """Text in which only the words count: one space for any white space, no relative targets."""
    return LINK_TARGET.sub("]()", " ".join(text.split()))


CLOSERS = r"[\"”’')\]*_`]"
NEXT_BLOCK = r"[ \t]*\n(?:[ \t]*\n|[ \t]*(?:(?:[-*+]|\d+[.)])[ \t]|\||#))"
ABBREVIATION = re.compile(r"\b(?:e\.g|i\.e|cf|al|vs|approx|[Ff]ig|[Nn]o|St|[A-Z])\.$")


def ends_sentence(text):
    match = re.search(rf"[.!?]{CLOSERS}*$", text)
    return bool(match) and not ABBREVIATION.search(text[:match.start() + 1])


def begins_statement(text, place):
    """Whether a sentence, list item, table row, heading or paragraph begins at this place."""
    before = text[:place].rstrip("#")
    behind = before.rstrip()
    if not behind or before[len(behind):].count("\n") >= 2 or ends_sentence(behind):
        return True
    line = before[before.rfind("\n") + 1:]
    if re.fullmatch(r"[ \t>]*(?:[-*+]|\d+[.)]|\|)[ \t]*", line):
        return True
    return not line.strip() and bool(
        re.match(r"[ \t]*(?:(?:[-*+]|\d+[.)])[ \t]|\||#)", text[place:]) or
        HEADING.match(behind[behind.rfind("\n") + 1:]))


def ends_statement(text, place):
    """Whether one ends here; its own full stop or a semicolon may follow."""
    return (not text[place:].strip() or bool(re.match(NEXT_BLOCK, text[place:])) or
            bool(re.match(rf"{CLOSERS}*[.!?;](?:{CLOSERS}|\s|$)", text[place:])) or
            ends_sentence(text[:place]))


# Between two protected texts of one sentence.
BETWEEN = re.compile(r"[\s,;]*(?:and)?\s*")


def bound(text, start, end, others):
    """Whether a protected text begins and ends with a statement, alone or together with the
    protected texts directly before and behind it."""
    first, last = start, end
    while not begins_statement(text, first):
        near = [a for a, b in others
                if a < first and b <= first and BETWEEN.fullmatch(text, b, first)]
        if not near:
            return False
        first = min(near)
    while not ends_statement(text, last):
        near = [b for a, b in others
                if b > last and a >= last and BETWEEN.fullmatch(text, last, a)]
        if not near:
            return False
        last = max(near)
    return True


def protected_places(page, row):
    """([(start, end)] of the protected text in what a reader sees of the page, a place near it)."""
    text = page.read
    length = int(row["length"])
    if row["compare"] == "bytes":
        starts = [0] + [m.end() for m in re.finditer("\n", text)]
        return ([(k, k + length) for k in starts if digest(text[k:k + length]) == row["sha256"]],
                text.find(row["first words"]))
    if not hasattr(page, "flat"):
        page.flat = flat(text)
        page.flat_words, page.words = ([m.span() for m in re.finditer(r"\S+", x)]
                                       for x in (page.flat, text))
    places = []
    near = -1
    for match in re.finditer(re.escape(row["first words"]), page.flat):
        # The same words of the text, which has as many words as the flat one.
        start, end = match.start(), match.start() + length
        first = bisect_right(page.flat_words, (start, len(page.flat))) - 1
        last = bisect_right(page.flat_words, (end - 1, len(page.flat))) - 1
        place = page.words[first][0] + start - page.flat_words[first][0]
        near = place if near < 0 else near
        if digest(page.flat[start:end]) == row["sha256"]:
            places.append((place, page.words[last][1] - (page.flat_words[last][1] - end)))
    return places, near


def references(page, start, end):
    """Where the reference links in this part of the page lead: "label=target", sorted."""
    text = page.body[start:end]
    targets = {label(m[1]): m[2] for m in DEFINITION.finditer(page.body)}
    names = [m[2] or m[1] for m in REFERENCE.finditer(text)]
    names += [m[1] for m in SHORTCUT.finditer(text)]
    return sorted({f"{label(name)}={targets[label(name)]}" for name in names
                   if label(name) in targets})


def check_protected_blocks(repository):
    problems = []
    notes = []
    ids = Counter(row["id"] for row in repository.protected)
    found = {}  # file: the places of its protected texts
    texts = []
    for row in repository.protected:
        name = row["file"]
        report = problems if row["class"] == "A" else notes
        if name not in repository.files:
            report.append((name, 1, f"{row['id']}: the file of this protected text does not exist"))
        elif row["compare"] == "file":
            if digest(repository.text(name)) != row["sha256"]:
                report.append((name, 1, f"{row['id']}: this document may change only with the "
                                        "project owner's word, and with its sha256 in "
                                        f"{row['table']}"))
        else:
            places, near = protected_places(repository.page(name), row)
            found.setdefault(name, set()).update(places)
            texts.append((row, places, near, report))
    for row, places, near, report in texts:
        name = row["file"]
        page = repository.page(name)
        about = f"{row['id']} ({row['kind']}): the protected text \"{row['first words']} ...\""
        line = page.line(max(places[-1][0] if places else near, 0))
        if not places:
            report.append((name, line, f"{about} is changed, gone, or in a comment or code block"))
            continue
        if len(places) != int(row["times"]):
            report.append((name, line, f"{about} stands here {len(places)} times instead of "
                                       f"{row['times']}"))
            continue
        for start, end in places:
            if not bound(page.read, start, end, found[name]):
                report.append((name, page.line(start),
                               f"{about} is only a part of a sentence here, and what stands around "
                               "it can turn it round"))
        start, end = places[0]
        if row["compare"] == "words":
            targets = [resolve(name, m[1]) for m in LINK_TARGET.finditer(page.read[start:end])]
            targets = ", ".join(path + (f"#{fragment}" if fragment else "")
                                for path, fragment in targets) or "-"
            if targets != row["links"]:
                report.append((name, line, f"{row['id']}: its links lead to {targets} instead of "
                                           f"{row['links']}"))
        targets = "; ".join(references(page, start, end)) or "-"
        if targets != row["references"]:
            report.append((name, line, f"{row['id']}: its reference links are {targets} instead of "
                                       f"{row['references']}"))
    for row in repository.protected:
        if ids[row["id"]] > 1:
            problems.append((row["table"], row["line"],
                             f"the id {row['id']} stands {ids[row['id']]} times"))
        if row["class"] not in {"A", "B"}:
            problems.append((row["table"], row["line"], "the class is A or B"))
    problems += repository.misplaced()
    counts = Counter(row["class"] for row in repository.protected)
    summary = [f"{counts['A']} protected texts checked; {counts['B']} of class B are a list for "
               "reading, which nothing enforces (--verbose shows what has changed in them)"]
    if repository.verbose:
        summary += [f"class B, not an error: {n}:{l}: {m}" for n, l, m in sorted(notes)]
    return problems, summary


# --- The structure of the pages (docs.structure) ------------------------------------------------

FOLDERS = ("docs/user/", "docs/processes/", "docs/procedures/", "docs/methods/", "docs/formats/",
           "docs/developer/")
ENTRIES = {"docs/README.md", "docs/getting-started.md", "docs/cli.md", "docs/python.md",
           "docs/roadmap.md"}
SPDX = "<!-- SPDX-License-Identifier: GPL-3.0-or-later -->"
# The states of a page: not written, moved text, and written, which has neither line.
NOT_WRITTEN = "This page is not written yet."
MOVED_TEXT = "This page holds text moved from the former documentation and is not rewritten yet."
UNFILLED = "not written yet"
UNFILLED_LINE = re.compile(rf"^(?:`\w+` · Menu: |Used by: ).*?({UNFILLED})", re.MULTILINE)
MARKER = re.compile(r"<!-- (BEGIN|END) GENERATED (\w+) (\S+) -->")
GENERATED_BLOCK = re.compile(r"<!-- BEGIN GENERATED (\w+ \S+) -->.*?<!-- END GENERATED \1 -->",
                             re.DOTALL)
# block: the section it stands in
GENERATED = {"PARAMETERS": "Parameters", "GPU": "GPU", "PREPROCESSING": "Parameters"}


def frame_commands(path):
    """The identifiers of the frame commands, from the list frame_command_declarations() returns,
    which the generator of the blocks goes through too (generate_blocks.cpp). The function of each
    declaration is called <identifier>_declaration. Were one ever called otherwise, this check
    and docs.process_coverage would contradict each other over the markers of its page."""
    match = re.search(r"\bframe_command_declarations\(\) \{[^{}]*\{([^{}]*)\}",
                      path.read_text(encoding="utf-8"))
    names = re.findall(r"&(\w+)_declaration\(\)", match[1]) if match else []
    if not names:
        raise SystemExit(f"{path}: the list in frame_command_declarations() is not there")
    return set(names)


def template_parts(repository, name, block):
    """(headings, markers, placeholders) of a block of a template: the second-level headings, those
    with a placeholder left out, (BEGIN or END, block) of each marker, and what stands in < >."""
    path = f"docs/developer/templates/{name}.md"
    blocks = []
    if path in repository.files:
        blocks = re.findall(r"^````markdown\n(.*?)^````$", repository.text(path),
                            re.DOTALL | re.MULTILINE)
    if len(blocks) <= block:
        return None
    text = re.sub(COMMENT, "", blocks[block], flags=re.DOTALL)
    return (re.findall(r"^## ([^<\n]+)$", blocks[block], re.MULTILINE),
            [marker[:2] for marker in MARKER.findall(blocks[block])],
            {" ".join(place.split()) for place in re.findall(r"<[^<>]+>", text)})


def is_bridge(page):
    return bool(re.search(r"^`\w+` · Menu: External Tools · ", page.visible, re.MULTILINE))


def generated_lines(page):
    """The numbers of the lines in generated blocks, their markers included."""
    return {number for block in GENERATED_BLOCK.finditer(page.text)
            for number in range(page.line(block.start()), page.line(block.end()) + 1)}


FREE = {"docs/user": "user", "docs/formats": "format"}  # folder: its template


def template_of(name, page, commands):
    """(template, block in it) a page follows to the letter, or None. Of the pages of
    docs/procedures/ only those of the frame commands have a declaration. Pages for users and on
    formats have templates too, of whose headings a page takes those it needs."""
    folder, file = posixpath.split(name)
    if file == "README.md":
        return None
    if folder == "docs/processes":
        return ("bridge", 0) if is_bridge(page) else ("process", 0)
    if folder == "docs/procedures" and file.removesuffix(".md") in commands:
        return ("process", 1)
    if folder in FREE:
        return (FREE[folder], 0)
    return ("method", 0) if folder == "docs/methods" else None


def own_text(page):
    """Whether a page has text beyond its skeleton: headings, the header line, comments and the
    generated blocks are none, and neither is the line that says the page is not written."""
    text = re.sub(COMMENT, "", GENERATED_BLOCK.sub("", page.text), flags=re.DOTALL)
    text = re.sub(r"^(?:#{1,6} .*|`\w+` · Menu: .*|Used by: .*)$", "", text, flags=re.MULTILINE)
    return any(line.strip() not in {"", NOT_WRITTEN, MOVED_TEXT} for line in text.split("\n"))


def check_state(repository, name, page, template):
    """(state, [(line, message)]): which of the three states a page is in, and whether it says so.
    Of a written page nothing of the skeleton may be left."""
    problems = []
    marks = []
    for match in re.finditer(rf"{CODE_SPAN}|{COMMENT}", page.visible, re.DOTALL):
        if match["ticks"] or match[0] == SPDX or MARKER.fullmatch(match[0]):
            continue
        line = page.line(match.start())
        if re.match(r"<!--\s*(?:MOVED|LINK)", match[0]):
            marks.append(line)
        if not ORIGIN_MARK.fullmatch(match[0]):
            problems.append((line, f"{' '.join(match[0].split())[:70]} is neither an origin mark "
                                   "(<!-- MOVED FROM <file> <lines> -->) nor a marker of a "
                                   "generated block"))
    state = MOVED_TEXT if marks else "" if own_text(page) else NOT_WRITTEN
    lines = page.read.split("\n")
    title = page.headings[0][0] if page.headings else 0
    for sentence, wrong in ((NOT_WRITTEN, "has text and still says"),
                            (MOVED_TEXT, "has no origin mark and still says")):
        says = [number for number, line in enumerate(lines, 1) if line == sentence]
        if sentence != state:
            problems += [(line, f"{wrong} \"{sentence}\"") for line in says[:1]]
        elif not says:
            has = "has origin marks" if marks else "has no text"
            problems.append((1, f"{has} and does not say \"{sentence}\""))
        elif len(says) > 1 or any(line.strip() for line in lines[title:says[0] - 1]):
            problems.append((says[-1], f"\"{sentence}\" stands once, directly under the title"))
    if state:
        return state, problems
    # A protected text stands word for word, also where it has the words of a placeholder. That
    # holds for class B too: no test enforces it, but its words are the project owner's as well.
    kept = [span for row in repository.protected
            if row["file"] == name and row["compare"] != "file"
            for span in protected_places(page, row)[0]]
    problems += [(page.line(match.start()), f"\"{UNFILLED}\" is left in this line")
                 for match in UNFILLED_LINE.finditer(page.read)
                 if not any(start <= match.start(1) < end for start, end in kept)]
    text = page.text.split("\n")  # with its code blocks, which are text of a section too
    generated = generated_lines(page)
    for index, (start, level, heading) in enumerate(page.headings):
        if level == 1:
            continue
        stop = next((n for n, l, _ in page.headings[index + 1:] if l <= level), len(text) + 1)
        below = {n for n, _, _ in page.headings}
        if not any(line.strip() and number not in below and
                   (number not in generated or heading in GENERATED.values())
                   for number, line in enumerate(text[start:stop - 1], start + 1)):
            problems.append((start, f"the section \"{heading}\" has no text"))
    parts = template_parts(repository, *template) if template else None
    flow = Flow(page.read)
    for place in sorted(parts[2]) if parts else ():
        for match in re.finditer(re.escape(place), flow.text):
            at = flow.place(match.start())
            line = page.line(at)
            if line not in generated and not any(start <= at < end for start, end in kept):
                problems.append((line, f"{place} is left from the template"))
    problems += formula_problems(page.text)
    return state, problems


def check_template(repository, name, page, commands):
    """(line, message) for the headings, the header line and the markers of a page."""
    problems = []
    template = template_of(name, page, commands)
    identifier = posixpath.basename(name).removesuffix(".md")
    markers = []
    if template:
        parts = template_parts(repository, *template)
        if parts is None:
            return [(1, f"docs/developer/templates/{template[0]}.md has no block for this page")]
        headings, markers, _ = parts
        if template[0] in FREE.values():
            headings = []
        lines = [(line, text) for line, level, text in page.headings if level == 2]
        last = 0
        for heading in headings:
            places = [line for line, text in lines if text == heading]
            if len(places) != 1:
                problems.append((places[1] if places else 1, f"the section \"{heading}\" of the "
                                 f"template stands here {len(places)} times instead of once"))
            elif places[0] < last:
                problems.append((places[0], f"the section \"{heading}\" stands in another place "
                                            "than in the template"))
            else:
                last = places[0]
        if template[0] == "method":
            if not re.search(r"^Used by: \S", page.read, re.MULTILINE):
                problems.append((1, "the line \"Used by: ...\" is missing"))
        elif template[0] not in FREE.values() and not re.search(
                rf"^`{identifier}` · Menu: ", page.read, re.MULTILINE):
            problems.append((1, f"the header line \"`{identifier}` · Menu: ...\" is missing"))
    found = [(page.line(m.start()), *m.groups()) for m in MARKER.finditer(page.visible)]
    if template == ("process", 1) and any(block == "PREPROCESSING" for _, _, block, _ in found):
        # Only some frame commands have this block; docs.process_coverage knows which.
        markers = [*markers, ("BEGIN", "PREPROCESSING"), ("END", "PREPROCESSING")]
    if [marker[1:] for marker in found] != [(*marker, identifier) for marker in markers]:
        blocks = " and one for ".join(block for kind, block in markers if kind == "BEGIN")
        problems.append((found[0][0] if found else 1, "the markers of the generated blocks are not "
                         + (f"one pair for {blocks} with the identifier {identifier}" if markers
                            else "allowed on this page")))
    else:
        for line, _, block, _ in found:
            if line not in page.section_lines(GENERATED[block]):
                problems.append((line, f"the markers for {block} stand outside the section "
                                       f"\"{GENERATED[block]}\""))
    return problems


# A list item or table row that begins with a link, whatever stands behind it.
INDEX_ENTRY = re.compile(r"^(?:[-*+][ \t]+|\|[ \t]*)\[(.+?)\]\(([^()\s]+)\)", re.MULTILINE)
MENU = re.compile(r"^`\w+` · Menu: ([^·\n]+?) · ", re.MULTILINE)


def check_index(repository, name):
    """(line, message) for the entries of an index: each is the title of its page, and stands under
    the group of the menu that the header line of its page names."""
    problems = []
    page = repository.page(name)
    for match in INDEX_ENTRY.finditer(page.read):
        line = page.line(match.start())
        path, _ = resolve(name, match[2])
        if not path.endswith(".md") or path not in repository.files:
            continue
        entry = repository.page(path)
        title = next((text for _, level, text in entry.headings if level == 1), "")
        if match[1] != title:
            problems.append((line, f"the entry \"{match[1]}\" is called \"{title}\" on its page"))
        menu = MENU.search(entry.read)
        group = next((text for number, level, text in reversed(page.headings)
                      if number < line and level > 1), "")
        if menu and menu[1] not in {group, UNFILLED}:
            problems.append((line, f"the entry \"{match[1]}\" stands under \"{group}\", its page "
                                   f"says \"Menu: {menu[1]}\""))
    return problems


def check_structure(repository):
    problems = []
    states = Counter()
    linked = {}  # index: the pages it links to
    commands = frame_commands(repository.commands_file)
    for name in repository.markdown("structure"):
        if not name.startswith("docs/"):
            continue
        page = repository.page(name)
        lines = page.text.split("\n")
        if name.startswith(FOLDERS) or name in ENTRIES:
            titles = [line for line, level, _ in page.headings if level == 1]
            if lines[0] != SPDX:
                problems.append((name, 1, f"the first line is not {SPDX}"))
            if len(titles) != 1:
                problems.append((name, titles[1] if titles else 1,
                                 f"{len(titles)} headings of the first level instead of one"))
            elif any(line.strip() for line in lines[1:titles[0] - 1]):
                problems.append((name, titles[0], "the title does not follow the first line"))
        problems += [(name, line, message)
                     for line, message in check_template(repository, name, page, commands)]
        state, wrong = check_state(repository, name, page, template_of(name, page, commands))
        states[state] += 1
        problems += [(name, line, message) for line, message in wrong]
        if posixpath.basename(name) == "README.md":
            linked[name] = set()
            problems += [(name, line, message) for line, message in check_index(repository, name)]
            for line, target in page.links()[0]:
                if EXTERNAL.match(target):
                    continue
                path, _ = resolve(name, target)
                linked[name].add(path)
                if path.endswith(".md") and path not in repository.files:
                    problems.append((name, line, f"the index names {path}, which does not exist"))
    for name in repository.markdown("structure"):
        folder = next((f for f in ("docs/", *FOLDERS) if name.startswith(f) and
                       (f != "docs/" or posixpath.dirname(name) == "docs")), None)
        if not folder or name == "docs/README.md":
            continue
        # The index of a folder is an entry of docs/README.md.
        index = "docs/README.md" if name == folder + "README.md" else folder + "README.md"
        if index not in linked:
            problems.append((name, 1, f"has no index: there is no {index}"))
        elif name not in linked[index]:
            problems.append((name, 1, f"is not linked from {index}"))
    problems += repository.stale("structure") + repository.misplaced()
    return problems, [f"{sum(states.values())} pages: {states['']} written, "
                      f"{states[MOVED_TEXT]} with moved text, {states[NOT_WRITTEN]} not written"]


CHECKS = {"links": check_links, "anchors": check_anchors,
          "source_references": check_source_references,
          "code_references": check_code_references, "checker": check_checker,
          "protected_blocks": check_protected_blocks, "structure": check_structure}


def report(problems):
    return [f"{name}:{line}: {message}" for name, line, message in sorted(set(problems))]


# --- The self-test ------------------------------------------------------------------------------

# Headings and the anchors GitHub gives them.
SLUGS = (
    ("Getting started", "getting-started"),
    ("Tests, and what they check", "tests-and-what-they-check"),
    ("`starbench-cli` and its options", "starbench-cli-and-its-options"),
    ("The colour space L\\*a\\*b\\*", "the-colour-space-lab"),
    ("File › Channels", "file--channels"),
    ("GPU & CPU", "gpu--cpu"),
    ("[A link](page.md) in a heading", "a-link-in-a-heading"),
    ("snake_case and _emphasis_", "snake_case-and-emphasis"),
    ("Größe in σ²", "größe-in-σ"),
    ("1.0.0 - 2026-01-01", "100---2026-01-01"),
)


# Credits as tests/credits_test.cpp holds them, and what they name.
CREDITS = """
    {"a", {"Idea of the lightness: VeraLux "
           "Curves, A. Author (GPL-3.0)", "Data of the lines: a chart, An Institute (CC0)"}},
    {"b", {"Code: RCD of librtprocess, B. Author (GPL-3.0)"}},
"""
CREDITED = ["RCD of librtprocess", "VeraLux Curves"]


def check_selftest():
    """Each folder of fixtures is a small repository in which every rule of one check is broken;
    expected.txt holds all that the check has to say about it, and nothing else."""
    problems = []
    for heading, expected in SLUGS:
        if slug(heading) != expected:
            problems.append(("tests/docs/check_docs.py", 1,
                             f"the anchor of \"{heading}\" is {slug(heading)}, not {expected}"))
    if credited(CREDITS) != CREDITED:
        problems.append(("tests/docs/check_docs.py", 1,
                         f"the credits name {credited(CREDITS)}, not {CREDITED}"))
    for check, function in CHECKS.items():
        folder = HERE / "fixtures" / check
        # Only the files of the fixture itself: git does not list a folder inside a repository
        # by the names seen from there.
        repository = Repository(folder, folder, REPOSITORY)
        repository.files = {name for name in repository.files if name != "expected.txt"
                            and not name.startswith(("allowances/", "protected/"))}
        got = report(function(repository)[0])
        wanted = (folder / "expected.txt").read_text(encoding="utf-8").splitlines()
        if not wanted:
            problems.append((f"tests/docs/fixtures/{check}/expected.txt", 1, "expects nothing"))
        for line in sorted(set(wanted) - set(got)):
            problems.append((f"tests/docs/fixtures/{check}/expected.txt",
                             wanted.index(line) + 1, f"not found: {line}"))
        for line in sorted(set(got) - set(wanted)):
            problems.append((f"tests/docs/fixtures/{check}/expected.txt", len(wanted),
                             f"found but not expected: {line}"))
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("check", choices=[*CHECKS, "checker_selftest"])
    parser.add_argument("--root", type=Path, default=REPOSITORY, help="the repository")
    parser.add_argument("--list", action="store_true",
                        help="with source_references: print every reference and its section")
    parser.add_argument("--entries", action="store_true",
                        help="with checker: print the entry in allowances/ each problem needs")
    parser.add_argument("--verbose", action="store_true",
                        help="with protected_blocks: print what has changed in class B")
    options = parser.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")
    notes = []
    if options.check == "checker_selftest":
        problems = check_selftest()
    else:
        root = options.root.resolve()
        repository = Repository(root, root / "tests/docs", root)
        repository.verbose = options.verbose
        if options.list and options.check == "source_references":
            for name, line, written, path, section in source_references(repository):
                print(f"{name}:{line}\t{path or written + ' (missing)'}\t{' | '.join(section)}")
        problems, notes = CHECKS[options.check](repository)
        if options.entries:
            notes += [f"{area(entry.split(chr(9))[2])}.tsv:\t{entry}"
                      for entry in repository.entries]
    for note in notes:
        print(note)
    lines = report(problems)
    for line in lines:
        print(line)
    print(f"docs.{options.check}: {len(lines)} problem{'' if len(lines) == 1 else 's'}")
    return 1 if lines else 0


if __name__ == "__main__":
    sys.exit(main())
