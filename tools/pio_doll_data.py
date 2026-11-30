# PlatformIO helper for the doll envs. "Upload Filesystem Image" on a doll env now uploads the
# spoken phrases (data_doll/**/*.wav) as ONE RAW BLOCK, not a LittleFS file system.
#
# Why: on 2026-11-30 LittleFS failed to read the phrase files at the same places every time
# ("read failed at byte 61440") and once crashed the doll inside its own read code. A raw block
# has nothing to go wrong: the doll reads bytes at known places (doll_parts.h, play_wav_file).
#
# Layout (little-endian), read by doll_parts::phrases_begin():
#   "LPHR"  count(u32)  then count x { name[32] (e.g. "/phrases/try_again.wav"), offset(u32), length(u32) }
#   then each WAV file, unchanged, starting on a 4-byte boundary. Offsets count from the block start.
import os
import struct

Import("env")  # noqa: F821 (PlatformIO provides it)

env.Replace(PROJECT_DATA_DIR=env.subst("$PROJECT_DIR/data_doll"))  # noqa: F821
env.Replace(ESP32_FS_IMAGE_NAME="phrases")  # noqa: F821 (the image file: .pio/build/<env>/phrases.bin)

NAME_BYTES = 32


def pack_phrases(data_dir):
    files = sorted(os.path.join(root, f) for root, _, names in os.walk(data_dir) for f in names
                   if f.lower().endswith(".wav"))
    if len(files) > 16:
        raise SystemExit("%d phrases: the doll reads at most 16 (doll_parts.h phrase_index)" % len(files))
    head = 8 + len(files) * (NAME_BYTES + 8)
    entries, body = b"", b""
    for path in files:
        name = "/" + os.path.relpath(path, data_dir).replace(os.sep, "/")
        if len(name.encode()) >= NAME_BYTES:
            raise SystemExit("phrase name too long (max %d): %s" % (NAME_BYTES - 1, name))
        with open(path, "rb") as f:
            data = f.read()
        if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
            raise SystemExit("not a WAV file: %s" % path)
        entries += struct.pack("<%dsII" % NAME_BYTES, name.encode(), head + len(body), len(data))
        body += data + b"\0" * (-len(data) % 4)
    return b"LPHR" + struct.pack("<I", len(files)) + entries + body, len(files)


def write_blob(target, source, env):
    blob, count = pack_phrases(env.subst("$PROJECT_DATA_DIR"))
    room = int(env.get("FS_SIZE", 0))
    if room and len(blob) > room:
        raise SystemExit("phrases are %d bytes, the doll's data area holds %d" % (len(blob), room))
    with open(str(target[0]), "wb") as f:
        f.write(blob)  # replaces the LittleFS image PlatformIO just made
    print("Phrases: %d WAV files, %d bytes, packed raw into %s" % (count, len(blob), target[0]))


# Listed twice in platformio.ini (pre: and post:). The post: pass runs after PlatformIO made its
# image target; we hook that exact node. Matching by path failed on Windows (relative .pio\\build).
if "DataToBin" in env["BUILDERS"] and set(COMMAND_LINE_TARGETS) & {"buildfs", "uploadfs"}:  # noqa: F821
    for image in env.Alias("buildfs")[0].children():  # noqa: F821
        env.AddPostAction(image, write_blob)  # noqa: F821
