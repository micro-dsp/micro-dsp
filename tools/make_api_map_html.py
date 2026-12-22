#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 mrtoy-me
"""Makes a web page from docs/API_MAP.md, so its Mermaid diagrams can be viewed and their boxes clicked.

usage: python tools/make_api_map_html.py [--live] [--pdf] [API_MAP.md [API_MAP.html]]
       (defaults: docs/API_MAP.md, and the same name with .html beside it; --pdf also writes the same name with .pdf)

The .md file is the one to edit; run this again afterwards. By default the diagrams are drawn in advance, by a
headless Chrome or Edge that opens the page and lets mermaid.js (fetched from the internet while this runs) draw
them: the result is one page of text and inline SVG, with no script, that opens anywhere without internet. With
--live, or when no Chrome or Edge is found, the page instead draws its diagrams when it is opened (needs internet
then). Handles the Markdown API_MAP.md uses: headings, paragraphs, lists, tables, `code`, **bold**,
[links](url) and ```mermaid blocks.
"""

import html
from pathlib import Path
import re
import subprocess
import sys
import tempfile

MERMAID = "https://cdn.jsdelivr.net/npm/mermaid@11/dist/mermaid.esm.min.mjs"

PAGE = """<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{title}</title>
<style>
  body {{ font: 17px/1.6 system-ui, sans-serif; color: #222; background: #fff; max-width: 1300px; margin: 0 auto;
         padding: 16px 24px 80px; }}
  h1 {{ font-size: 26px; }}
  h2 {{ font-size: 20px; margin-top: 48px; padding-top: 12px; border-top: 1px solid #ccc; }}
  a.top {{ font-size: 13px; font-weight: normal; margin-left: 12px; }}
  code {{ font: 14px ui-monospace, Consolas, monospace; background: #f1f1ee; padding: 1px 4px; border-radius: 3px; }}
  table {{ border-collapse: collapse; margin: 12px 0; }}
  th, td {{ border: 1px solid #ccc; padding: 4px 10px; text-align: left; vertical-align: top; }}
  th {{ background: #f1f1ee; }}
  pre.mermaid {{ background: #fafaf8; border: 1px solid #ddd; border-radius: 6px; padding: 12px; overflow-x: auto;
                text-align: center; font-size: 20px; }}
  pre.mermaid svg {{ max-width: none; }}
  pre.mermaid a {{ cursor: pointer; }}
  .note {{ font-size: 13px; color: #666; }}
  @page {{ size: A4 portrait; margin: 12mm; }}
  @media print {{
    body {{ max-width: none; padding: 0; }}
    pre.mermaid {{ overflow: visible; break-inside: avoid; }}
    pre.mermaid svg {{ width: auto; height: auto; max-width: 100%; max-height: 235mm; }}
    table, h2, h3 {{ break-inside: avoid; break-after: avoid; }}
    a.top {{ display: none; }}
  }}
</style>
</head>
<body>
<p class="note">Made from {source} by tools/make_api_map_html.py: edit the .md file and run the script again. In the
first three diagrams a box opens its section. A diagram wider than the page scrolls sideways.</p>
{body}
<script type="module">
  import mermaid from "{mermaid}";
  mermaid.initialize({{ startOnLoad: false, securityLevel: "loose", theme: "neutral",
                       themeVariables: {{ fontSize: "20px", edgeLabelBackground: "#fafaf8" }},
                       flowchart: {{ useMaxWidth: false, htmlLabels: true, padding: 12, nodeSpacing: 30,
                                    rankSpacing: 36, curve: "basis" }} }});
  // one diagram at a time: drawing them all at once can mix their contents
  const blocks = [...document.querySelectorAll("pre.mermaid")];
  for (let i = 0; i < blocks.length; i++) {{
    try {{
      const {{ svg }} = await mermaid.render("diagram" + i, blocks[i].textContent);
      blocks[i].innerHTML = svg;
    }} catch (error) {{
      blocks[i].textContent = "DIAGRAM FAILED: " + error.message;
    }}
  }}
</script>
</body>
</html>
"""


def slug(text):
    """The anchor GitHub gives a heading: lower case, punctuation dropped, spaces to hyphens."""
    kept = re.sub(r"[^\w\- ]", "", text.strip().lower())
    return kept.replace(" ", "-")


def inline(text):
    """`code`, **bold** and [links](url) in one line of text."""
    out = html.escape(text, quote=False)
    out = re.sub(r"`([^`]+)`", r"<code>\1</code>", out)
    out = re.sub(r"\*\*([^*]+)\*\*", r"<strong>\1</strong>", out)
    return re.sub(r"\[([^\]]+)\]\(([^)]+)\)", r'<a href="\2">\1</a>', out)


def table(rows):
    cells = [[c.strip() for c in r.strip().strip("|").split("|")] for r in rows]
    head, body = cells[0], cells[2:]  # cells[1] is the |---|---| line
    out = ["<table>", "<tr>" + "".join(f"<th>{inline(c)}</th>" for c in head) + "</tr>"]
    out += ["<tr>" + "".join(f"<td>{inline(c)}</td>" for c in r) + "</tr>" for r in body]
    return out + ["</table>"]


def convert(lines):
    out, i, title = [], 0, "API map"
    while i < len(lines):
        line = lines[i]
        if line.startswith("```"):
            kind = line[3:].strip()
            j = i + 1
            while j < len(lines) and not lines[j].startswith("```"):
                j += 1
            text = html.escape("\n".join(lines[i + 1 : j]), quote=False)
            out.append(f'<pre class="mermaid">\n{text}\n</pre>' if kind == "mermaid" else f"<pre><code>{text}</code></pre>")
            i = j + 1
        elif line.startswith("#"):
            level = len(line) - len(line.lstrip("#"))
            text = line[level:].strip()
            if level == 1:
                title = text
                out.append(f'<h1 id="top">{inline(text)}</h1>')
            else:
                out.append(f'<h{level} id="{slug(text)}">{inline(text)}<a class="top" href="#top">to the top</a></h{level}>')
            i += 1
        elif line.startswith("|"):
            j = i
            while j < len(lines) and lines[j].startswith("|"):
                j += 1
            out += table(lines[i:j])
            i = j
        elif line.startswith("- "):
            items = []
            while i < len(lines) and (lines[i].startswith("- ") or (lines[i].startswith("  ") and items)):
                if lines[i].startswith("- "):
                    items.append(lines[i][2:])
                else:
                    items[-1] += " " + lines[i].strip()
                i += 1
            out += ["<ul>"] + [f"<li>{inline(item)}</li>" for item in items] + ["</ul>"]
        elif line.strip():
            j = i
            while j < len(lines) and lines[j].strip() and not lines[j].startswith(("#", "|", "- ", "```")):
                j += 1
            out.append("<p>" + inline(" ".join(part.strip() for part in lines[i:j])) + "</p>")
            i = j
        else:
            i += 1
    return title, "\n".join(out)


BROWSERS = [
    r"C:\Program Files\Google\Chrome\Application\chrome.exe",
    r"C:\Program Files (x86)\Google\Chrome\Application\chrome.exe",
    r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
    r"C:\Program Files\Microsoft\Edge\Application\msedge.exe",
    "/usr/bin/google-chrome",
    "/usr/bin/chromium",
    "/usr/bin/chromium-browser",
    "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
]


def find_browser():
    for name in BROWSERS:
        if Path(name).exists():
            return name
    return None


def draw_in_advance(live_page, browser):
    """Opens the live page in a headless Chrome or Edge, lets mermaid.js draw the diagrams, and returns the finished
    page with the diagrams as inline SVG and without the script, so it needs no internet to be opened."""
    with tempfile.TemporaryDirectory() as profile:  # its own profile: never hands over to a browser already running
        command = [browser, "--headless=new", "--disable-gpu", "--no-first-run", f"--user-data-dir={profile}",
                   "--virtual-time-budget=30000", "--dump-dom", live_page.resolve().as_uri()]
        done = subprocess.run(command, capture_output=True, timeout=180, check=False)
    dom = done.stdout.decode("utf-8", errors="replace")
    dom = re.sub(r'<script type="module">.*?</script>', "", dom, flags=re.DOTALL)
    drawn = dom.count('<pre class="mermaid"')
    svgs = len(re.findall(r'<pre class="mermaid"[^>]*>\s*<svg', dom))
    if not drawn or svgs != drawn or "DIAGRAM FAILED" in dom or "Syntax error" in dom:
        sys.exit(f"The browser drew {svgs} of {drawn} diagrams (is there an internet connection?); nothing written.")
    dom = re.sub(r"In the\s+first three diagrams a box opens its section\. A diagram wider than the page scrolls "
                 r"sideways\.",
                 "The diagrams are drawn in advance: this page needs no internet. In the first three a box opens "
                 "its section.", dom)
    return dom


def print_pdf(browser, page, pdf):
    """Prints the finished page to a PDF with the same headless browser: opens in any PDF viewer, nothing else needed."""
    pdf.unlink(missing_ok=True)
    with tempfile.TemporaryDirectory() as profile:
        command = [browser, "--headless=new", "--disable-gpu", "--no-first-run", f"--user-data-dir={profile}",
                   "--no-pdf-header-footer", f"--print-to-pdf={pdf.resolve()}", page.resolve().as_uri()]
        subprocess.run(command, capture_output=True, timeout=180, check=False)
    if not pdf.exists():
        sys.exit("The browser did not write the PDF.")


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    live = "--live" in sys.argv
    here = Path(__file__).resolve().parent.parent
    source = Path(args[0]) if args else here / "docs" / "API_MAP.md"
    target = Path(args[1]) if len(args) > 1 else source.with_suffix(".html")
    title, body = convert(source.read_text(encoding="utf-8").splitlines())
    page = PAGE.format(title=html.escape(title), source=html.escape(source.name), body=body, mermaid=MERMAID)
    browser = None if live else find_browser()
    if live or browser is None:
        if not live:
            print("No Chrome or Edge found: writing the page that draws its diagrams when opened (needs internet).")
        target.write_text(page, encoding="utf-8")
        print(f"{target} written from {source} (diagrams drawn when the page is opened)")
        return
    with tempfile.TemporaryDirectory() as folder:
        live_page = Path(folder) / "live.html"
        live_page.write_text(page, encoding="utf-8")
        finished = draw_in_advance(live_page, browser)
    target.write_text(finished, encoding="utf-8")
    print(f"{target} written from {source} (diagrams drawn in advance, no internet needed to open it)")
    if "--pdf" in sys.argv:
        pdf = target.with_suffix(".pdf")
        print_pdf(browser, target, pdf)
        print(f"{pdf} written (A4 portrait)")


if __name__ == "__main__":
    main()
