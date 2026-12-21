# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the documentation: links, anchors, references from the sources, names, protected text.

Usage: check_docs.py [--root <folder>] [--list] <check>

Checks (each is the ctest docs.<check>, see tests/CMakeLists.txt):
  links              relative links and images of the Markdown files lead to files
  anchors            the #fragment of such a link names a heading or anchor of its target
  source_references  documents named in code, build files and texts of the program exist, and so
                     do the sections of docs/architecture.md, in its table of former sections
  checker            names of other programs, and wording that compares with them
  protected_blocks   statements on licences, data, services and consent stand unchanged
  structure          first line, title, headings and markers of a page, its entry in an index
  checker_selftest   this program finds what is wrong in tests/docs/fixtures

Problems are printed as "file:line: message", sorted, with their number; the exit status is then 1.
allowances.tsv beside this file holds the exceptions, each with its reason. An exception that no
longer applies is a problem as well. Needs Python 3.10 or newer and nothing else.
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

# --- Names and wording (docs.checker) -----------------------------------------------------------

# The list of names is the one of tests/credits_test.cpp. These of them may stand in citations of
# sources; the others nowhere.
CITATION_NAMES = {"pixinsight", "pleiades", "dspx", "pcl::"}
CITATION_DOCUMENTS = LEGAL - {"docs/privacy.md"}
CITATION_FOLDERS = ("docs/processes/", "docs/procedures/", "docs/methods/", "docs/developer/")

# Programs a comparison would name, for the pattern "as <program> does".
PROGRAMS = ("Siril|Seti Astro Suite Pro|SASpro|GraXpert|StarNet|DeepSNR|RC-Astro|VeraLux|"
            "DeepSkyStacker|GIMP|Krita|ASTAP|Montage|SExtractor|AstroDrizzle|LibRaw")

# Comparison wording. A space stands for any white space within a paragraph.
COMPARISONS = (
    ("like <Name>", r"\b[Ll]ike (?:the )?[A-Z][A-Za-z]+"),
    ("<name>-style", r"\b[A-Za-z]+-style\b"),
    ("other programs", r"\b[Oo]ther (?:[a-z-]+ )?programs\b"),
    ("unlike", r"\b[Uu]nlike\b"),
    ("as <program> does", rf"\b[Aa]s (?:{PROGRAMS})(?: [A-Za-z]+)? (?:does|do)\b"),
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
        self.folders = {""}
        for name in self.files:
            while name := posixpath.dirname(name):
                self.folders.add(name)
        self.names_file = code / "tests/credits_test.cpp"
        self.commands_file = code / "engine/src/frames/frame_commands.cpp"
        self.data = data
        self.data_name = (data / "allowances.tsv").relative_to(root).as_posix()
        self.allowances = read_table(data / "allowances.tsv",
                                     ["kind", "check", "file", "text", "until", "reason"])
        self.used = set()
        self.texts = {}
        self.pages = {}

    def text(self, name):
        if name not in self.texts:
            self.texts[name] = (self.root / name).read_text(encoding="utf-8")
        return self.texts[name]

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
        text = " ".join(text.split())
        found = False
        for row in self.allowances:
            if [row[key] for key in ("kind", "check", "file", "text")] == ["allow", check, name,
                                                                           text]:
                self.used.add(row["line"])
                found = True
        return found

    def stale(self, check):
        """Entries of allowances.tsv that have nothing to allow any more, or are incomplete."""
        problems = []
        for row in self.allowances:
            if row["check"] != check:
                continue
            gone = f"allows \"{row['text']}\" in {row['file']}, which is not there"
            if row["kind"] not in {"allow", "exempt"} or not row["reason"]:
                problems.append((self.data_name, row["line"],
                                 "an entry is \"allow\" or \"exempt\" and has a reason"))
            elif row["kind"] == "exempt":
                if not any(fnmatch.fnmatchcase(name, row["file"]) for name in self.files):
                    problems.append((self.data_name, row["line"],
                                     f"exempts {row['file']}, which does not exist"))
            elif row["file"] in self.files and self.exempt(check, row["file"]):
                # Not looked for while the whole file is exempt, but the text has to be there.
                if row["text"] not in (" ".join(line.split())
                                       for line in self.text(row["file"]).split("\n")):
                    problems.append((self.data_name, row["line"], gone))
            elif row["line"] not in self.used:
                problems.append((self.data_name, row["line"], gone))
        return problems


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
                    r"(?:\s+(?:\"[^\"]*\"|'[^']*'|\([^()]*\)))?\s*\)")
REFERENCE = re.compile(r"\[((?:[^\[\]\\]|\\.)+)\]\[((?:[^\[\]\\]|\\.)*)\]")
SHORTCUT = re.compile(r"(?<!\])\[((?:[^\[\]\\]|\\.)+)\](?![\[(:])")
FILE_AUTOLINK = re.compile(r"<([\w.-]+(?:/[\w.-]+)*\.\w+)(#[^<>\s]*)?>")
ATTRIBUTE = re.compile(r"<\w+\b[^<>]*?\b(?:href|src|srcset)=\"([^\"]*)\"", re.DOTALL)
TAG = re.compile(r"<\w+\b[^<>]*>", re.DOTALL)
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
        self.visible = "\n".join(visible)
        body = re.sub(r"<!--.*?-->", lambda m: blank(m[0]), self.visible, flags=re.DOTALL)
        # Code spans end within their paragraph.
        body = re.sub(r"(?<![`\\])(`+)(?!`)((?:(?!\n[ \t]*\n).)+?)(?<!`)\1(?!`)",
                      lambda m: blank(m[0]), body, flags=re.DOTALL)
        for tag in TAG.finditer(body):
            self.anchors.update(re.findall(r"\b(?:id|name)=\"([^\"]+)\"", tag[0]))
        self.body = body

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
        for match in DEFINITION.finditer(self.body):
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
        for line, name, used in definitions.values():
            if not used:
                problems.append((line, f"the definition [{name}] is not used"))
        for match in FILE_AUTOLINK.finditer(body):
            targets.append((self.line(match.start()), match[1] + (match[2] or "")))
        for match in ATTRIBUTE.finditer(body):
            targets.append((self.line(match.start(1)), match[1]))
        return ([(line, target[1:-1] if target.startswith("<") else target)
                 for line, target in targets], problems)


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
        if path != FORMER:
            continue
        for section in sections:
            right = (section[1:] in map(slug, former) if section.startswith("#")
                     else label(section) in former)
            if not right and not repository.allowed("source_references", name, section):
                problems.append((name, line, f"names the section \"{section}\" of {FORMER}, which "
                                             "its table of former sections does not have"))
    named = sum(1 for reference in found if reference[4])
    notes = [f"{len(found)} references in {len({r[0] for r in found})} files, {named} of them "
             f"to a section (--list shows them; that it exists is checked for {FORMER} only)"]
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


def wording(pattern, flags=0):
    """A pattern in which a space is white space without an empty line."""
    return re.compile(pattern.replace(" ", r"(?:[ \t]*\n[ \t]*|[ \t]+)"), flags)


def check_checker(repository):
    problems = []
    names = [(name, wording(re.escape(name).replace(r"\ ", " "), re.IGNORECASE))
             for name in restricted_names(repository.names_file)]
    comparisons = [(name, wording(pattern)) for name, pattern in COMPARISONS]
    for name in repository.markdown("checker"):
        page = repository.page(name)
        lines = page.text.split("\n")
        sources = set()
        if name.startswith(CITATION_FOLDERS) and posixpath.basename(name) != "README.md":
            sources = page.section_lines("Sources")
        found = []
        for restricted, pattern in names:
            if restricted in CITATION_NAMES and name in CITATION_DOCUMENTS:
                continue
            for match in pattern.finditer(page.text):
                line = page.line(match.start())
                if restricted not in CITATION_NAMES:
                    found.append((line, f"\"{restricted}\" is not named in the documentation"))
                elif line not in sources:
                    found.append((line, f"\"{restricted}\" stands in citations only (a section "
                                        "\"Sources\" of a process, procedure, method or "
                                        "developer page, or a legal document)"))
        if (name == "README.md" or name.startswith("docs/")) and name not in LEGAL:
            for kind, pattern in comparisons:
                for match in pattern.finditer(page.text):
                    found.append((page.line(match.start()),
                                  f"\"{' '.join(match[0].split())}\" ({kind}) may compare with "
                                  "another program"))
        for line, message in found:
            if not repository.allowed("checker", name, lines[line - 1]):
                problems.append((name, line, message))
    return problems + repository.stale("checker"), []


LINK_TARGET = re.compile(r"\]\((?![A-Za-z][A-Za-z0-9+.-]*:)([^()\s]*)\)")


# Where a text came from in the documentation overhaul; the marks go when a page is written.
ORIGIN_MARK = re.compile(r"^<!-- (?:MOVED|MOVED AND REWORDED|LINK DEFINITIONS) FROM .* -->$", re.M)


def digest(text):
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def flat(text):
    """Text in which only the words count: one space for any white space, no relative targets."""
    return LINK_TARGET.sub("]()", " ".join(text.split()))


def without_marks(text):
    """The text with spaces for its origin marks, so that every place in it stays where it is."""
    return ORIGIN_MARK.sub(lambda m: " " * len(m[0]), text)


def check_protected_blocks(repository):
    table = repository.data / "protected-blocks.tsv"
    problems = []
    notes = []
    ids = Counter()
    flats = {}
    rows = read_table(table, ["id", "class", "file", "compare", "times", "length", "sha256",
                              "links", "first words", "kind"])
    for row in rows:
        ids[row["id"]] += 1
        name = row["file"]
        length = int(row["length"])
        report = problems if row["class"] == "A" else notes
        if name not in repository.files:
            report.append((name, 1, f"{row['id']}: the file of this protected text does not exist"))
            continue
        text = repository.text(name)
        if row["compare"] == "file":
            if digest(text) != row["sha256"]:
                report.append((name, 1, f"{row['id']}: this document may change only with the "
                                        "project owner's word, and with its sha256 in "
                                        "tests/docs/protected-blocks.tsv"))
            continue
        if row["compare"] == "bytes":
            starts = [0] + [m.end() for m in re.finditer("\n", text)]
            places = [k for k in starts if digest(text[k:k + length]) == row["sha256"]]
            near = text.find(row["first words"])
        else:
            text = without_marks(text)
            if name not in flats:
                page = flat(text)
                flats[name] = page, *([m.start() for m in re.finditer(r"\S+", x)]
                                      for x in (page, text))
            page, flat_words, words = flats[name]
            near = -1
            places = []
            for match in re.finditer(re.escape(row["first words"]), page):
                # The same word of the text, which has as many words as the flat one.
                place = words[bisect_right(flat_words, match.start()) - 1]
                near = place if near < 0 else near
                if digest(page[match.start():match.start() + length]) == row["sha256"]:
                    places.append(place)

        def line(k, text=text):
            return text.count("\n", 0, k) + 1 if k >= 0 else 1
        if len(places) != int(row["times"]):
            message = (f"{row['id']} ({row['kind']}): the protected text \"{row['first words']} "
                       f"...\" stands here {len(places)} times instead of {row['times']}")
            if not places:
                message = (f"{row['id']} ({row['kind']}): the protected text "
                           f"\"{row['first words']} ...\" is changed or gone")
            report.append((name, line(places[-1] if places else near), message))
            continue
        if row["compare"] == "words" and row["links"] != "-":
            stretch = text[places[0]:]
            targets = [resolve(name, m[1]) for m in LINK_TARGET.finditer(stretch)]
            targets = [path + (f"#{fragment}" if fragment else "") for path, fragment in targets]
            wanted = row["links"].split(", ")
            if targets[:len(wanted)] != wanted:
                report.append((name, line(places[0]), f"{row['id']}: its links lead to "
                               f"{', '.join(targets[:len(wanted)])} instead of {row['links']}"))
    for name, count in ids.items():
        if count > 1:
            problems.append(("tests/docs/protected-blocks.tsv", 1,
                             f"the id {name} stands {count} times"))
    counts = Counter(row["class"] for row in rows)
    summary = [f"{counts['A']} protected texts checked, {counts['B']} of class B only reported"]
    return problems, summary + [f"class B, not an error: {n}:{l}: {m}" for n, l, m in sorted(notes)]


# --- The structure of the pages (docs.structure) ------------------------------------------------

FOLDERS = ("docs/user/", "docs/processes/", "docs/procedures/", "docs/methods/", "docs/formats/",
           "docs/developer/")
ENTRIES = {"docs/README.md", "docs/getting-started.md", "docs/cli.md", "docs/python.md",
           "docs/roadmap.md"}
SPDX = "<!-- SPDX-License-Identifier: GPL-3.0-or-later -->"
NOT_WRITTEN = "This page is not written yet."
MARKER = re.compile(r"<!-- (BEGIN|END) GENERATED (\w+) (\S+) -->")
GENERATED = {"PARAMETERS": "Parameters", "GPU": "GPU"}  # block: the section it stands in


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
    """(headings, markers) of a block of a template: the second-level headings, those with a
    placeholder left out, and (BEGIN or END, block) of each marker."""
    path = f"docs/developer/templates/{name}.md"
    blocks = []
    if path in repository.files:
        blocks = re.findall(r"^````markdown\n(.*?)^````$", repository.text(path),
                            re.DOTALL | re.MULTILINE)
    if len(blocks) <= block:
        return None
    return (re.findall(r"^## ([^<\n]+)$", blocks[block], re.MULTILINE),
            [marker[:2] for marker in MARKER.findall(blocks[block])])


def template_of(name, page, commands):
    """(template, block in it) a page follows to the letter, or None. Of the pages of
    docs/procedures/ only those of the frame commands have a declaration."""
    folder, file = posixpath.split(name)
    if file == "README.md":
        return None
    if folder == "docs/processes":
        bridge = re.search(r"^`\w+` · Menu: External Tools · ", page.visible, re.MULTILINE)
        return ("bridge", 0) if bridge else ("process", 0)
    if folder == "docs/procedures" and file.removesuffix(".md") in commands:
        return ("process", 1)
    return None


def own_text(page):
    """Whether a page has text beyond its skeleton: headings, the header line, comments and the
    generated blocks are none, and neither is the line that says the page is not written."""
    text = re.sub(r"<!-- BEGIN GENERATED (\w+ \S+) -->.*?<!-- END GENERATED \1 -->", "", page.text,
                  flags=re.DOTALL)
    text = re.sub(r"<!--.*?-->", "", text, flags=re.DOTALL)
    text = re.sub(r"^(?:#{1,6} .*|`\w+` · Menu: .*|Used by: .*)$", "", text, flags=re.MULTILINE)
    return any(line.strip() not in {"", NOT_WRITTEN} for line in text.split("\n"))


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
        headings, markers = parts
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
        if not re.search(rf"^`{identifier}` · Menu: ", page.visible, re.MULTILINE):
            problems.append((1, f"the header line \"`{identifier}` · Menu: ...\" is missing"))
    found = [(page.line(m.start()), *m.groups()) for m in MARKER.finditer(page.visible)]
    if [marker[1:] for marker in found] != [(*marker, identifier) for marker in markers]:
        blocks = " and one for ".join(block for kind, block in markers if kind == "BEGIN")
        problems.append((found[0][0] if found else 1, "the markers of the generated blocks are not "
                         + (f"one pair for {blocks} with the identifier {identifier}" if markers
                            else "allowed on this page")))
    elif template:
        for line, _, block, _ in found:
            if line not in page.section_lines(GENERATED[block]):
                problems.append((line, f"the markers for {block} stand outside the section "
                                       f"\"{GENERATED[block]}\""))
    return problems


def check_structure(repository):
    problems = []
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
        says = [number for number, line in enumerate(page.visible.split("\n"), 1)
                if line == NOT_WRITTEN]
        title = page.headings[0][0] if page.headings else 0
        if not own_text(page):
            if not says:
                problems.append((name, 1, f"has no text and does not say \"{NOT_WRITTEN}\""))
            elif len(says) > 1 or any(line.strip() for line in lines[title:says[0] - 1]):
                problems.append((name, says[-1], f"\"{NOT_WRITTEN}\" stands once, directly under "
                                                 "the title"))
        elif says:
            problems.append((name, says[0], f"has text and still says \"{NOT_WRITTEN}\""))
        if posixpath.basename(name) == "README.md":
            linked[name] = set()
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
    return problems + repository.stale("structure"), []


CHECKS = {"links": check_links, "anchors": check_anchors,
          "source_references": check_source_references, "checker": check_checker,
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


def check_selftest():
    """Each folder of fixtures is a small repository in which every rule of one check is broken;
    expected.txt holds all that the check has to say about it, and nothing else."""
    problems = []
    for heading, expected in SLUGS:
        if slug(heading) != expected:
            problems.append(("tests/docs/check_docs.py", 1,
                             f"the anchor of \"{heading}\" is {slug(heading)}, not {expected}"))
    for check, function in CHECKS.items():
        folder = HERE / "fixtures" / check
        # Only the files of the fixture itself: git does not list a folder inside a repository
        # by the names seen from there.
        repository = Repository(folder, folder, REPOSITORY)
        repository.files -= {"expected.txt", "allowances.tsv", "protected-blocks.tsv"}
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
    options = parser.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")
    notes = []
    if options.check == "checker_selftest":
        problems = check_selftest()
    else:
        root = options.root.resolve()
        repository = Repository(root, root / "tests/docs", root)
        if options.list and options.check == "source_references":
            for name, line, written, path, section in source_references(repository):
                print(f"{name}:{line}\t{path or written + ' (missing)'}\t{' | '.join(section)}")
        problems, notes = CHECKS[options.check](repository)
    for note in notes:
        print(note)
    lines = report(problems)
    for line in lines:
        print(line)
    print(f"docs.{options.check}: {len(lines)} problem{'' if len(lines) == 1 else 's'}")
    return 1 if lines else 0


if __name__ == "__main__":
    sys.exit(main())
