"""The December #198 symptom needs both counters in the same Game Over window."""
import contextlib
import io
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/vita"))
from fps60_summary import game_over, windows


def sample(n, late, waits, span=300):
    text = (f"[{n}] vita vblank {n}: {span} vblanks in 5005 ms (59.9 per second), 300 pictures, {late} vblanks late\n"
            f"[{n}] vita present {n}: 240 ticks; per tick us: logic draw 8840\n")
    if waits is not None:
        text += f"[{n + 1}] vita pres {n}: 240 frames on core 1; {waits} waits for a free buffer, 0 too big\n"
    return text


OVER = "[  300] vita where: ARTISANS HOME (level 10), gamestate 5 game over\n"
PLAY = "[  610] vita where: ARTISANS HOME (level 10), gamestate 0 playing\n"


class GameOver(unittest.TestCase):
    def check(self, log, code):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "spyro.log"
            path.write_text(log)
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                self.assertEqual(game_over(windows(path)), code)
            return out.getvalue()

    def test_thresholds(self):
        text = self.check(OVER + sample(600, 50, 200), 1)
        self.assertIn("MATCH", text)
        self.assertIn("240", text)
        self.check(OVER + sample(600, 49, 240) + sample(900, 60, 199), 0)

    def test_state_changes(self):
        self.check(OVER + sample(600, 0, 0) + PLAY + sample(900, 60, 240), 0)
        self.check(OVER + sample(300, 60, 240), 1)
        self.check(OVER + sample(300, 0, 0), 2)

    def test_missing_data(self):
        self.check(sample(600, 60, 240), 2)
        self.check(OVER + sample(600, 0, 0) + sample(900, 0, None), 2)
        self.check(OVER + sample(600, 60, 240, 150), 2)


if __name__ == "__main__":
    unittest.main()
