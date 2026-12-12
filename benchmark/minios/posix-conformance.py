"""Run MiniOS's native POSIX subset checks in fresh AArch64 VMs."""

import tempfile

from smoke import check_external_image, make


def main():
    """Build a temporary system and check both single- and multi-core execution."""
    with tempfile.TemporaryDirectory(prefix="minios-posix-") as build:
        settings = ("ARCH=arm64", f"BUILD={build}")
        make(*settings, "all")
        check_external_image(settings, 15, build, posix_only=True)


if __name__ == "__main__":
    main()
