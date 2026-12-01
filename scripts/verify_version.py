import sys,re
from pathlib import Path

def expected_version():
    if len(sys.argv) > 2:
        version = sys.argv[2]
    else:
        version = re.search(r'set\(VITA_VERSION\s+"(\d{2}\.\d{2})"', (Path(__file__).resolve().parent.parent / 'CMakeLists.txt').read_text()).group(1)
    if not re.fullmatch(r'\d{2}\.\d{2}', version):
        raise SystemExit('Invalid expected APP_VER')
    return version

