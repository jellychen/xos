"""Identify the exact Warp CPU input and output bytes, including headers and signed zeros."""

from contextlib import contextmanager
import hashlib


class FixtureWriter:
    """Update the checksum on each successfully written binary block."""

    def __init__(self, stream):
        self.stream = stream
        self.digest = hashlib.sha256()
        self.size = 0

    def write(self, data):
        """Reject partial writes rather than publishing a checksum for a truncated fixture."""
        if self.stream.write(data) != len(data):
            raise OSError("Short binary reference write")
        self.digest.update(data)
        self.size += len(data)


@contextmanager
def binary_output(destination):
    """Use the same wire format for a file and an inherited pipe descriptor."""
    with open(destination, "wb") as stream:
        writer = FixtureWriter(stream)
        yield writer
    print(f"PARALLIX_FIXTURE,{writer.size},{writer.digest.hexdigest()}", flush=True)
