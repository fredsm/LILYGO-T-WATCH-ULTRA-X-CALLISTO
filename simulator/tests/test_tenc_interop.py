import pathlib
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / "tools"))
import tenc

def main():
    with tempfile.TemporaryDirectory() as folder:
        p = pathlib.Path(folder)
        key = b"strong test passphrase"
        data = bytes(i % 256 for i in range(12345))
        (p / "plain").write_bytes(data)
        tenc.convert(p / "plain", p / "python", key, 1, False)
        subprocess.run([sys.argv[1], str(p / "cpp"), str(p / "python")], check=True)
        tenc.convert(p / "cpp", p / "restored", key, 1, True)
        assert (p / "restored").read_bytes() == data
        try:
            tenc.convert(p / "cpp", p / "wrong", b"incorrect long passphrase", 1, True)
        except tenc.InvalidTag:
            assert not (p / "wrong").exists()
        else:
            raise AssertionError("wrong key accepted")
        try:
            tenc.convert(p / "cpp", p / "restored", key, 1, True)
        except FileExistsError:
            assert (p / "restored").read_bytes() == data
        else:
            raise AssertionError("destination overwritten")
if __name__ == "__main__":
    main()
