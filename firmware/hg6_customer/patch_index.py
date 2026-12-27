import pathlib

base = pathlib.Path.home() / "8Mb_extracted/littlefs/html"
html = (base / "index.html").read_text()
js = (base / "javascript.js").read_text()

# Display select: add Time+Dash (mode 4)
old = '<option value="2">date</option>'
assert old in html
html = html.replace(old, old + '\n\t    <option value="4">Time+Dash</option>', 1)

# JS: null-guard all querySelector/getElementById addEventListener uses
import re
js = re.sub(r"(document\.querySelector\('#[^']+'\))\.addEventListener",
            lambda m: f"({m.group(1)}||document.createElement('div')).addEventListener", js)
for name in ("colorPicker0", "colorPicker1", "colorsecond2", "clickCounter"):
    js = js.replace(f"{name}.addEventListener", f"{name} && {name}.addEventListener")
# timelist element does not exist in the HTML: guard the whole listener
js = re.sub(r'(const selectf = document\.getElementById\("timelist"\);)'
            r'(\s*selectf\.addEventListener\("change", function\(\) \{.*?\}\);)',
            lambda m: m.group(1) + '\n\tif (selectf) {' + m.group(2) + ' }',
            js, flags=re.S)

def write_h(path, var, content, comment):
    with open(path, "w") as f:
        f.write(comment + "\n")
        f.write(f'static const char {var}[] PROGMEM = R"HTML(')
        f.write(content)
        f.write(')HTML";\n')

write_h(pathlib.Path.home() / "hg6_patched_index.h", "INDEX_PATCHED", html,
        "/* Patched copy of stock /html/index.html: adds Time+Dash (mode 4). */")
write_h(pathlib.Path.home() / "hg6_patched_js.h", "JS_PATCHED", js,
        "/* Patched copy of stock /html/javascript.js: null-guarded listeners. */")
print("patched index", len(html), "js", len(js))
