import pathlib

base = pathlib.Path(r'C:\Users\iCS\Documents\deepseek-harness\default-workspace\app0-extract')
out = pathlib.Path(r'C:\Users\iCS\Documents\deepseek-harness\default-workspace\hg6\hg6_customer')

def write_h(name, var, content, comment):
    with open(out / name, 'wb') as f:
        f.write((comment + '\n').encode())
        f.write(f'static const char {var}[] PROGMEM = R"HTML('.encode())
        f.write(content.encode('utf-8', 'replace'))
        f.write(b')HTML";\n')
    print(name, len(content))

write_h('hg6_app0_index.h', 'INDEX_APP0',
        (base / 'index.html').read_text(),
        '/* Stock V1.0.9 index.html, extracted from app0.bin (gzip, 0x65FEC). */')
write_h('hg6_app0_js.h', 'JS_APP0',
        (base / 'javascript.js').read_bytes().decode('latin-1'),
        '/* Stock V1.0.9 javascript.js, extracted from app0.bin (gzip, 0x655BD). */')
write_h('hg6_app0_css.h', 'CSS_APP0',
        (base / 'style.css').read_bytes().decode('latin-1'),
        '/* Stock V1.0.9 style.css, extracted from app0.bin (gzip, 0x64322). */')
