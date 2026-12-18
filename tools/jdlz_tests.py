"""Checks of tools/jdlz.py: compress() round-trips and every stream it makes is one the game's reader (FUN_00573700) ends exactly at its
end. A stream whose last token spent the last bit of a flag byte must carry the next flag byte: without it the game's count of bytes left
stepped past 0 and it wrote on past its buffer (the hub's GlobalB.lzc crashed the game at boot)."""
import os
import random
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from jdlz import compress, decompress, game_reads_cleanly  # noqa: E402


def main() -> int:
    rng = random.Random(1)
    ends_on_eight = 0
    for _ in range(400):
        size, alphabet = rng.randint(1, 3000), rng.randint(1, 256)
        data = bytes(rng.randrange(alphabet) for _ in range(size)) * (rng.randint(1, 5) if rng.random() < 0.5 else 1)
        stream = compress(data)
        assert decompress(stream) == data, "compress no se lee igual"
        assert game_reads_cleanly(stream), "el lector del juego no acaba en el final"
        ends_on_eight += 1
    print(f"jdlz: {ends_on_eight} flujos se leen igual y el lector del juego acaba en su final")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
