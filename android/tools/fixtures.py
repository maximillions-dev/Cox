"""Construct the native VM's CB1 fixtures. Tests compare bytes with web/runner.js."""
from pathlib import Path


def planner(large):
    if large:
        songs = [(60 + i * 47 % 241, f"Faixa {i+1} · Ceará") for i in range(100)]
    else:
        songs = [(192, "Domingo na Praia"), (174, "Farol"), (248, "Último Ônibus"),
                 (227, "Depois da Chuva"), (204, "Maré Alta")]
    stdin = "\n".join(f"{n // 60}:{n % 60:02d}|{title}" for n, title in songs)
    lines = []
    music = 0
    for i, (seconds, title) in enumerate(songs):
        lines.append(f"ROW|{music + i * 15}|{seconds}|{title}")
        music += seconds
    gaps = (len(songs) - 1) * 15
    total = music + gaps
    remaining = (21600 if large else 1200) - total
    lines.append(f"TOTAL|{len(songs)}|{music}|{gaps}|{total}|{remaining}")
    return stdin, "\n".join(lines) + "\n"


def timestamps(offset):
    def stamp(ms):
        ms = max(0, ms + offset)
        return f"[{ms // 60000:02d}:{ms // 1000 % 60:02d}.{ms % 1000:03d}]"

    lines = []
    for i in range(1000):
        if i % 100 == 0:
            lines.append("[ar:Test]")
        else:
            tags = stamp(i * 127)
            if i % 10 == 0:
                tags += stamp(i * 127 + 27)
            lines.append(f"{tags}Faixa {i} — São Paulo")
    return "\n".join(lines) + "\n"


def build(root: Path):
    dest = root / "build/assets/fixtures"
    programs = root / "programs"
    for filename in ("setlist.cox", "loop.cox", "array.cox", "shift.cox", "lib/clock.cox"):
        path = dest / filename
        path.parent.mkdir(exist_ok=True, parents=True)
        source = (programs / filename).read_text(encoding="utf-8")
        path.write_bytes(source.encode("utf-8"))
    cases = {
        "edit": planner(False),
        "check": ("", ""),
        "plan": planner(True),
        "loop": ("", "1495447523\n"),
        "array": ("", "92941158829\n"),
        "shift": (timestamps(0), timestamps(-250)),
    }
    for key, (stdin, stdout) in cases.items():
        (dest / f"{key}.in").write_bytes(stdin.encode("utf-8"))
        (dest / f"{key}.out").write_bytes(stdout.encode("utf-8"))
