"""Execute the pinned, unmodified ROBOTIS SDK against the real C component."""

from __future__ import annotations

import argparse
import ctypes
import importlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import urllib.request
import zipfile
import io


SDK_SHA = "e1252983b43d87ed56cb25e38a12c835e53cd933"
SDK_ARCHIVE = f"https://api.github.com/repos/ROBOTIS-GIT/DynamixelSDK/zipball/{SDK_SHA}"
CPP_SOURCES = (
    "protocol2_packet_handler.cpp", "group_handler.cpp", "group_sync_read.cpp", "group_bulk_read.cpp",
    "group_fast_sync_read.cpp", "group_fast_bulk_read.cpp", "group_sync_write.cpp", "group_bulk_write.cpp",
)


def sdk_sources(cache: Path) -> Path:
    """Fetch selected official files unchanged into a commit-specific temporary cache."""
    root = cache / SDK_SHA
    marker = root / ".complete"
    if marker.exists() and all((root / "c++/src/dynamixel_sdk" / name).exists()
                               for name in CPP_SOURCES):
        return root
    request = urllib.request.Request(SDK_ARCHIVE, headers={"User-Agent": "dynamixel-component-SIL"})
    print(f"Downloading official SDK commit {SDK_SHA}", flush=True)
    with urllib.request.urlopen(request, timeout=90) as response:
        archive = zipfile.ZipFile(io.BytesIO(response.read()))
    for item in archive.infolist():
        relative = Path(*Path(item.filename).parts[1:])
        text = relative.as_posix()
        selected = (
            text.startswith("python/src/dynamixel_sdk/") and text.endswith(".py")
            or text.startswith("c++/include/dynamixel_sdk/") and text.endswith(".h")
            or text.startswith("c++/src/dynamixel_sdk/") and relative.name in CPP_SOURCES
        )
        if not selected or ".." in relative.parts:
            continue
        target = root / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(archive.read(item))
    marker.write_text(SDK_SHA, encoding="ascii")
    return root


def run(command: list[str], environment: dict[str, str]) -> None:
    """Run one compiler or regression command and propagate any failure."""
    subprocess.run(command, env=environment, check=True)


def build(sil: Path, sdk: Path, output: Path, compiler: Path) -> tuple[Path, Path]:
    """Compile unchanged protocol sources, the C bridge, and official C++ SDK classes."""
    output.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    env["PATH"] = str(compiler.parent) + os.pathsep + env.get("PATH", "")
    cxx = compiler.with_name("g++.exe" if os.name == "nt" else "g++")
    common = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-Wpedantic", "-O2",
              f"-I{sil.parent}", f"-I{sil.parent.parent / 'base'}"]
    objects = []
    for source in (sil / "sdk_bridge.c", sil.parent / "dynamixel.c"):
        target = output / (source.stem + ".o")
        run([str(compiler), *common, "-c", str(source), "-o", str(target)], env)
        objects.append(str(target))
    library = output / ("sdk_bridge.dll" if os.name == "nt" else "sdk_bridge.so")
    run([str(compiler), "-shared", *objects, "-o", str(library)], env)
    sdk_include = sdk / "c++/include/dynamixel_sdk"
    sdk_flags = ["-std=c++11", "-O2", f"-I{sdk_include}"]
    cpp_objects = []
    for filename in CPP_SOURCES:
        target = output / (Path(filename).stem + ".o")
        source = sdk / "c++/src/dynamixel_sdk" / filename
        # Upstream SDK warnings are not changed or suppressed in the source cache.
        run([str(cxx), *sdk_flags, "-c", str(source), "-o", str(target)], env)
        cpp_objects.append(str(target))
    own_cpp = output / "sdk_fast.o"
    if os.name == "nt":
        sdk_flags.append("-DWINDLLEXPORT")
    run([str(cxx), *sdk_flags, "-Wall", "-Wextra", "-Werror", "-Wpedantic",
         "-c", str(sil / "sdk_fast.cpp"), "-o", str(own_cpp)], env)
    executable = output / ("sdk_fast.exe" if os.name == "nt" else "sdk_fast")
    run([str(cxx), *objects, *cpp_objects, str(own_cpp), "-static-libgcc", "-static-libstdc++",
         "-o", str(executable)], env)
    return library, executable


def load_bridge(path: Path) -> ctypes.CDLL:
    """Load the strictly compiled fixture and define its exact C ABI."""
    lib = ctypes.CDLL(str(path))
    byte_pointer = ctypes.POINTER(ctypes.c_uint8)
    signatures = {
        "sdk_bus_init": ([ctypes.c_uint32], ctypes.c_int),
        "sdk_bus_write": ([byte_pointer, ctypes.c_uint32], ctypes.c_uint32),
        "sdk_bus_step": ([ctypes.c_uint32], None),
        "sdk_bus_read": ([byte_pointer, ctypes.c_uint32], ctypes.c_uint32),
        "sdk_bus_clear": ([], None),
        "sdk_bus_counter": ([ctypes.c_uint32], ctypes.c_uint32),
        "sdk_bus_set": ([ctypes.c_uint8, ctypes.c_uint16, ctypes.c_uint8], ctypes.c_int),
        "sdk_bus_get": ([ctypes.c_uint8, ctypes.c_uint16], ctypes.c_int),
    }
    for name, (arguments, result) in signatures.items():
        function = getattr(lib, name)
        function.argtypes = arguments
        function.restype = result
    return lib


class FixturePort:
    """Only bytes and elapsed time are simulated; all packet logic is official SDK."""

    def __init__(self, lib: ctypes.CDLL):
        """Bind the real C protocol and initialize the SDK transport attributes."""
        self.lib = lib
        self.is_using = False
        self.deadline = 0
        self.last_write = bytes()

    def clearPort(self) -> None:
        """Clear controller RX bytes using the official SDK port method name."""
        self.lib.sdk_bus_clear()

    def writePort(self, packet: list[int]) -> int:
        """Deliver the official SDK's encoded instruction unchanged."""
        self.last_write = bytes(packet)
        data = (ctypes.c_uint8 * len(packet)).from_buffer_copy(self.last_write)
        return self.lib.sdk_bus_write(data, len(packet))

    def readPort(self, length: int) -> bytes:
        """Advance devices and return actual response bytes for the SDK decoder."""
        self.lib.sdk_bus_step(1)
        data = (ctypes.c_uint8 * length)()
        size = self.lib.sdk_bus_read(data, length)
        return bytes(data[:size])

    def setPacketTimeout(self, length: int) -> None:
        """Set a deterministic 8N1 one-megabit deadline with fixed bus margin."""
        self.deadline = self.lib.sdk_bus_counter(1) + length * 10 + 10000

    def setPacketTimeoutMillis(self, duration: float) -> None:
        """Support official SDK operations that use an explicit duration."""
        self.deadline = self.lib.sdk_bus_counter(1) + int(duration * 1000)

    def isPacketTimeout(self) -> bool:
        """Report packet timeout while the official SDK waits for bytes."""
        return self.lib.sdk_bus_counter(1) >= self.deadline


def ordinary_sdk(sdk: Path, lib: ctypes.CDLL) -> None:
    """Exercise the four actual Python Group APIs and direct status-error decoding."""
    sys.path.insert(0, str(sdk / "python/src"))
    dxl = importlib.import_module("dynamixel_sdk")
    expected = [0x12, 0x34, 0x56, 0x78]
    ids = (3, 7, 4)
    for chunk in (1, 2, 7, 256):
        assert lib.sdk_bus_init(chunk) == 0
        port = FixturePort(lib)
        packet = dxl.Protocol2PacketHandler()
        write = dxl.GroupSyncWrite(port, packet, 132, 4)
        for node in ids:
            assert write.addParam(node, expected)
        assert not write.addParam(3, expected)
        assert write.txPacket() == dxl.COMM_SUCCESS
        assert lib.sdk_bus_counter(3) == 3
        assert lib.sdk_bus_counter(4) == 0
        for node in ids:
            assert [lib.sdk_bus_get(node, 132 + i) for i in range(4)] == expected
        sync = dxl.GroupSyncRead(port, packet, 132, 4)
        for node in ids:
            assert sync.addParam(node)
        assert not sync.addParam(3)
        assert sync.txRxPacket() == dxl.COMM_SUCCESS
        for node in ids:
            assert sync.isAvailable(node, 132, 4)
            assert sync.getData(node, 132, 4) == 0x78563412
        for node in ids:
            for i, byte in enumerate((0xFF, 0xFF, 0xFD, 0x00)):
                assert lib.sdk_bus_set(node, 132 + i, byte) == 0
        assert sync.txRxPacket() == dxl.COMM_SUCCESS
        for node in ids:
            assert sync.getData(node, 132, 4) == 0x00FDFFFF
        assert lib.sdk_bus_counter(2) == 0

        bulk_write = dxl.GroupBulkWrite(port, packet)
        entries = ((3, 140, expected), (7, 144, [0xAA, 0x55]), (4, 148, [0x67]))
        for node, address, data in entries:
            assert bulk_write.addParam(node, address, len(data), data)
        assert not bulk_write.addParam(7, 144, 2, [0xAA, 0x55])
        assert bulk_write.txPacket() == dxl.COMM_SUCCESS
        assert lib.sdk_bus_counter(3) == 6
        bulk = dxl.GroupBulkRead(port, packet)
        for node, address, data in entries:
            assert [lib.sdk_bus_get(node, address + i) for i in range(len(data))] == data
            assert bulk.addParam(node, address, len(data))
        assert not bulk.addParam(7, 144, 2)
        assert bulk.txRxPacket() == dxl.COMM_SUCCESS
        assert bulk.getData(3, 140, 4) == 0x78563412
        assert bulk.getData(7, 144, 2) == 0x55AA
        assert bulk.getData(4, 148, 1) == 0x67
        assert lib.sdk_bus_counter(2) == 0

        # The Python Group API discards raw device errors, so use its official
        # low-level read API to verify exact error propagation independently.
        assert lib.sdk_bus_set(7, 512, 0x84) == 0
        _data, result, error = packet.readTxRx(port, 7, 144, 2)
        assert result == dxl.COMM_SUCCESS and error == 0x84
        assert lib.sdk_bus_set(7, 512, 0) == 0
        assert bulk.txRxPacket() == dxl.COMM_SUCCESS

        # Mutate an actual SDK-produced packet, reject its CRC, then replay the
        # unmodified official request. No local packet encoder is used here.
        good = port.last_write
        bad = bytearray(good)
        bad[-1] ^= 1
        port.clearPort()
        port.writePort(bad)
        lib.sdk_bus_step(3000)
        assert lib.sdk_bus_counter(0) == 0
        assert bulk.txRxPacket() == dxl.COMM_SUCCESS
        assert bulk.getData(7, 144, 2) == 0x55AA
        assert lib.sdk_bus_counter(2) == 0

        # This pinned Python SDK discards addStuffing's replacement list in
        # txPacket. Record the upstream limitation without relaxing the slave's
        # required framing checks; the actual C++ SDK verifies stuffed writes.
        writes_before = lib.sdk_bus_counter(3)
        broken = dxl.GroupSyncWrite(port, packet, 160, 4)
        assert broken.addParam(3, [0xFF, 0xFF, 0xFD, 0x00])
        assert broken.txPacket() == dxl.COMM_SUCCESS
        assert b"\xff\xff\xfd\x00" in port.last_write[8:]
        assert b"\xff\xff\xfd\xfd" not in port.last_write[8:]
        assert lib.sdk_bus_counter(3) == writes_before
        assert bulk.txRxPacket() == dxl.COMM_SUCCESS
        if chunk == 1:
            print("KNOWN UPSTREAM DEFECT: Python SDK txPacket ignores addStuffing's new list; invalid stuffed-write traffic is correctly rejected. Actual C++ SDK stuffed writes are tested separately.", flush=True)
    print("PASS actual ROBOTIS Python SDK: SyncRead/SyncWrite/BulkRead/BulkWrite, 4 chunk sizes, stuffing, raw errors, duplicates, malformed recovery")


def main() -> int:
    """Build and run reproducible official-SDK/component interoperability tests."""
    parser = argparse.ArgumentParser()
    parser.add_argument("--cc", default=shutil.which("gcc") or "C:/msys64/ucrt64/bin/gcc.exe")
    parser.add_argument("--cache", type=Path, default=Path(tempfile.gettempdir()) / "dynamixel-official-sdk")
    args = parser.parse_args()
    compiler = Path(args.cc).resolve()
    sdk = sdk_sources(args.cache)
    sil = Path(__file__).resolve().parent
    output = args.cache / "component-build"
    print(f"SDK={SDK_SHA}\nCC={compiler}\nPython={sys.executable}", flush=True)
    library, executable = build(sil, sdk, output, compiler)
    ordinary_sdk(sdk, load_bridge(library))
    environment = os.environ.copy()
    environment["PATH"] = str(compiler.parent) + os.pathsep + environment.get("PATH", "")
    run([str(executable)], environment)
    print("PASS official SDK interoperability: all six Sync/Bulk instruction classes")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
