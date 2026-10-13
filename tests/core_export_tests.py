"""Independent journal wire-format and CLI failure/publication checks."""
import csv
import os
import pathlib
import struct
import subprocess
import sys
import tempfile
import time
import zlib


def frame(sequence, located):
    data = bytearray(144)
    data[:4] = b"WHJ1"
    data[4:8] = bytes((1, 1, 0, 1))
    struct.pack_into("<QQq", data, 8, sequence, 1000, 1791892800)
    data[32:34] = bytes((2, 3))  # GNSS clock, WPA2
    struct.pack_into("<HHh", data, 34, 36, 5180, -57)
    data[40:46] = bytes((2, 17, 0, 0, 0, sequence))
    ssid = b'comma,"snout"'
    data[46:46 + len(ssid)] = ssid
    if located:
        data[79:82] = bytes((1, 3, 0))  # valid receiver DR, zero satellites
        struct.pack_into("<Qddfff", data, 84, 1000, 50.06143, 19.93658, 0, 4, 12)
    struct.pack_into("<I", data, 140, zlib.crc32(data[:140]))
    return data


def main():
    binary = pathlib.Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="warhog-export-") as temporary:
        directory = pathlib.Path(temporary)
        source = directory / "journal.bin"
        source.write_bytes(frame(1, False) + frame(2, True))

        def run(name, fmt="diagnostic", success=True):
            output = directory / name
            result = subprocess.run([str(binary), "--input", str(source), "--output", str(output),
                                     "--format", fmt], capture_output=True, text=True)
            assert (result.returncode == 0) == success, result.stderr
            if not success:
                assert not output.exists(), result.stdout
                assert not pathlib.Path(str(output) + ".tmp").exists()
            return output

        diagnostic = run("all.csv")
        with diagnostic.open(newline="") as stream:
            rows = list(csv.DictReader(stream))
        assert len(rows) == 2
        assert rows[0]["Latitude"] == "" and rows[0]["Exportable"] == "0"
        assert rows[1]["PositionSource"] == "DR" and rows[1]["Exportable"] == "1"
        assert rows[0]["SSID"] == 'comma,"snout"'
        wigle = run("wigle.csv", "wigle")
        with wigle.open(newline="") as stream:
            assert stream.readline().startswith("WigleWifi-1.6,")
            rows = list(csv.DictReader(stream))
        assert len(rows) == 1 and rows[0]["Frequency"] == "5180"
        assert rows[0]["FirstSeen"] == "2026-10-13 12:00:00"
        before = diagnostic.read_bytes()
        result = subprocess.run([str(binary), "--input", str(source), "--output", str(diagnostic)],
                                capture_output=True)
        assert result.returncode != 0 and diagnostic.read_bytes() == before
        # A dangling symlink still occupies an output name. Following it in
        # the existence check must not let publication replace the link.
        dangling = directory / "occupied.csv"
        missing = directory / "absent-target.csv"
        try:
            dangling.symlink_to(missing)
        except (NotImplementedError, OSError):
            if os.name != "nt":
                raise
            # Windows may require symlink privileges.
        else:
            result = subprocess.run([str(binary), "--input", str(source), "--output", str(dangling)],
                                    capture_output=True)
            assert result.returncode != 0
            assert dangling.is_symlink() and dangling.readlink() == missing
            assert not missing.exists()
            assert not pathlib.Path(str(dangling) + ".tmp").exists()

        if sys.platform.startswith("linux"):
            # Hold the input open so a competing writer can claim the output
            # after initial validation has started, before it is published.
            fifo = directory / "live-journal.fifo"
            os.mkfifo(fifo)
            writer = os.open(fifo, os.O_RDWR | os.O_NONBLOCK)
            contested = directory / "contested.csv"
            temporary_csv = pathlib.Path(str(contested) + ".tmp")
            process = subprocess.Popen([str(binary), "--input", str(fifo), "--output", str(contested)],
                                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            try:
                deadline = time.monotonic() + 5
                while not temporary_csv.exists() and time.monotonic() < deadline:
                    assert process.poll() is None
                    time.sleep(0.01)
                assert temporary_csv.exists(), "export did not start"
                contested.write_bytes(b"another writer's data\n")
                os.write(writer, frame(1, False))
                os.close(writer)
                writer = None
                process.communicate(timeout=10)
                assert process.returncode != 0
                assert contested.read_bytes() == b"another writer's data\n"
                assert not temporary_csv.exists()
            finally:
                if writer is not None:
                    os.close(writer)
                if process.poll() is None:
                    process.kill()
                    process.communicate()
        corrupt = frame(2, True)
        corrupt[95] ^= 1
        source.write_bytes(frame(1, False) + corrupt)
        run("corrupt.csv", success=False)
        source.write_bytes(frame(1, False) + frame(2, True)[:-1])
        run("truncated.csv", success=False)
        source.write_bytes(frame(1, False) + frame(3, True))
        run("gap.csv", success=False)
        source.write_bytes(b"")
        run("empty.csv")
    print("journal export: diagnostic/WiGLE rows and failure publication checks passed")


if __name__ == "__main__":
    main()
