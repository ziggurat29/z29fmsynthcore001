"""Guard: committed fm_tables.c must match tools/gen_tables.py output."""
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent


def test_tables_current():
    r = subprocess.run([sys.executable, str(ROOT / "tools" / "gen_tables.py"), "--check"],
                       capture_output=True, text=True)
    assert r.returncode == 0, r.stderr


def test_sin_table_linear():
    """the FM_OPT_LIN sine: Q14 quarter wave, monotonic, full scale at the top"""
    sys.path.insert(0, str(ROOT / "tools"))
    import gen_tables
    s = gen_tables.sin_table()
    assert len(s) == 256
    assert all(a <= b for a, b in zip(s, s[1:]))
    assert 0 < s[0] < 200
    assert s[255] == 16384
    assert max(s) <= 16384
