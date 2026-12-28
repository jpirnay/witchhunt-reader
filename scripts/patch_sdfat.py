"""
PlatformIO pre-build hook: apply the SdFat patches in scripts/sdfat_patches/ to the
SdFat copy this env builds (.pio/libdeps/<env>/SdFat).

Ported from crosspoint-reader PR #3685 ("perf: keep FAT sectors in a separate SdFat
cache", Sung-jin Brian Hong / @serialx). The two patches are theirs, verbatim:

  0001  FsCache: invalidate the cache after a failed sector read. With SHARED_SPI
        (how every SPI board here mounts the card), SdSpiCard::readSectors() fills
        the cache buffer and only then sends CMD12; if CMD12 fails, the cache still
        names the previous sector while holding the new one's bytes. A later
        CACHE_FOR_WRITE of that sector writes those bytes back -- to both FAT copies
        when it is a FAT sector.
  0002  SdFatConfig: let -DUSE_SEPARATE_FAT_CACHE=1 (platformio.ini) override the
        ARM-only default, so FAT lookups stop evicting the file/directory sector.

One more is OURS, not upstream's (see its header):

  0003  FatPartition: with the separate FAT cache, sync the FAT before the
        directory sector, the order the single shared cache gave by eviction, so a
        power cut mid-sync cannot leave an entry pointing at clusters the FAT
        still marks free.

And one mostly from crosspoint-reader PR #3969 ("fix: keep SdFat's free cluster
search moving forward after a delete", Tuan Q. Nguyen / @martinqnguyen), theirs
verbatim apart from the init() hunks:

  0004  FatPartition: freeing a cluster no longer pulls the free cluster search
        back down to it; the search wraps once instead. Each O_TRUNC rewrite of a
        file low on the card made the next new file read the FAT from there to
        the free space, some 2,000 sectors on a 16 GB card half full. Ours on
        top: a FAT32 mount starts the search at the FSInfo next-free hint,
        range-checked, instead of at cluster 2, and cacheSync() keeps that
        hint at the search start (its header half rides in 0003, since one
        patch owns each file).

Two more are ours (see their headers):

  0005  FatFile: a new folder's cluster is zeroed eight sectors a write from a
        zeroed block, not one sector a write through the cache.
        And a folder that grows is not marked as changed: held open, its entry was
        written again at every long name a lookup passed.
  0006  ExFatFile: the same for exFAT, whose 128 KB clusters made a new folder
        256 single-sector writes (X4 Pro: 298 and 636 ms for a first open's two).

And two are ours for the serial test API (CMD:CARDFAULT, lib/hal/CardReadFault.h):

  0007  FsCache: a build with SERIAL_TEST_API=1 asks CardReadFault before each read
        of the card, so a test can make reads fail. Every other build compiles the
        same code as without the patch.
  0008  ExFatPartition: the same for exFAT.

And four are ours for what a power cut or a refused access leaves in a folder; 0004, 0005
and 0006 hold the rest of it, since one patch owns each file
(test/sdfat_alloc/SdFatPowerCutTest.cpp):

  0009  FatFileLFN: a long name whose entry was never written no longer hides the
        files after it, and the entry of a removed or emptied file goes before its clusters.
  0010  ExFatPartition: freeing clusters that are free already is no error, so a
        file whose removal was cut short can be removed, and the search for a
        free one ends on a full card.
  0011  ExFatFile: an entry left without its others is not taken for a file, nor
        for the start of the next one.
  0012  FsStructs: a mark for an entry whose clusters another name may have, too.
        rename() (0005, 0006) sets it while both names can be on the card.

Their safety gates come along too: SdFat must be exactly the release the patches were
reviewed against, and every file a patch touches must hash to that release's bytes or
to the reviewed patched bytes. Everything is checked before anything is written, and
an already-patched file is left untouched so incremental builds recompile nothing.
Bumping SdFat therefore means re-reviewing every patch and re-deriving PATCHES.

What differs from upstream:
  * A pre: hook that looks the copy up in this env's libdeps dir, in the shape of
    patch_uzlib.py / patch_wolfssl.py, rather than a post: hook walking the
    resolved lib builders. PlatformIO installs lib_deps before it starts SCons, so
    the copy is already there; and running before pioarduino's SDK-only pass
    blanks lib_deps means that pass needs no special case. A second, detached copy
    (SdFat@x.y.z) fails the build, since which one gets compiled is then a guess.
  * Line endings. The patch text is normalised to LF and handed to git on stdin: a
    Windows checkout under core.autocrlf=true has CRLF .patch files, which do not
    apply to the LF registry sources. And git runs with system/global config off
    and core.autocrlf=false, or Git for Windows' system-wide autocrlf plus SdFat's
    own `* text=auto` .gitattributes rewrite the WHOLE patched file as CRLF. Both
    were reproduced on Windows; the hash gate is what catches the second.
  * The set of .patch files must match PATCHES exactly, so a new patch cannot be
    dropped in without its hashes and silently skipped.

Runs as a PlatformIO pre: hook and standalone:
  python scripts/patch_sdfat.py              # every .pio/libdeps/*/SdFat
  python scripts/patch_sdfat.py DIR [DIR..]  # the given SdFat directories
"""

import glob
import hashlib
import os
import subprocess
import sys

try:
    Import("env")  # noqa: F821 -- provided by PlatformIO when run as a build hook
    PIO_ENV = env  # noqa: F821
    PROJECT_DIR = env["PROJECT_DIR"]  # noqa: F821
except (NameError, Exception):  # not under PlatformIO -> standalone invocation
    PIO_ENV = None
    PROJECT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

PATCH_DIR = os.path.join(PROJECT_DIR, "scripts", "sdfat_patches")

# Must match the greiman/SdFat pin in platformio.ini.
SDFAT_VERSION = "2.3.1"

# patch -> (file it changes, sha256 of SdFat 2.3.1's file, sha256 once patched).
# Applied in this order.
PATCHES = (
    (
        "0001-invalidate-failed-cache-fill.patch",
        "src/common/FsCache.cpp",
        "ba4f99dd660c7c6a747b20abcf11354379aa689115d1ee1ad1cf9577706a67bb",
        "f46a551f97c674ab00c9c25385af7c370a776725f17e14502fcc357858f583da",
    ),
    (
        "0002-allow-separate-fat-cache-override.patch",
        "src/SdFatConfig.h",
        "7889975cad262158e1623c873730210c41c55c2198830d668952b82e588ff7cc",
        "32104db82acc857b70c7fe20740afbffa9f7dee0a7c685c106febfa989fdbe77",
    ),
    (
        "0003-sync-fat-cache-before-data-cache.patch",
        "src/FatLib/FatPartition.h",
        "fb91c81beac2779a0d4b08e886a5fefdf8062b8ad422ccec4e178ae4e88b72e5",
        "9e29bbda9fa9bb932e669bb0905ca3bb33c4f804ec23590e5845d916d0c2e79a",
    ),
    (
        "0004-keep-free-cluster-search-moving-forward.patch",
        "src/FatLib/FatPartition.cpp",
        "36163b3dc4ee985da9a6c6fb99b635fb5b63255d35fa5b3ccc1778db1534c0fe",
        "15bf921b29603dd2c98850c4ccfce19f20b259f720352e407f2e2e7168de510c",
    ),
    (
        "0005-zero-new-folder-cluster-fat.patch",
        "src/FatLib/FatFile.cpp",
        "c1757a57ea134df2aab650d2db109b7d731f66cf309e5a070a9b50667c258948",
        "a819fb925dc7cac8cfdf8f1026cfee44fe2be47b6c034e34e605fbe846f75737",
    ),
    (
        "0006-zero-new-folder-cluster-exfat.patch",
        "src/ExFatLib/ExFatFileWrite.cpp",
        "439e1fe566bc04c8e53962eeb8bdd91c89d5358cfff20bcf8be90c742e683ea4",
        "0bd3bd20d23f77464bb6eb7a9ef60102a645a24326dd7f21c8e8fe3da2ea982d",
    ),
    (
        "0007-fail-card-reads-in-test-builds.patch",
        "src/common/FsCache.h",
        "8bfdfac0ce212fb0db0353acf8974aa79b30bb20e66e2c324d00acf6b327f19c",
        "190f513bf084b2f39848cf1d9c813719c9558229830ccbaab45623fa5dbbff00",
    ),
    (
        "0008-fail-card-reads-in-test-builds-exfat.patch",
        "src/ExFatLib/ExFatPartition.h",
        "7d542a80c4e68c52ec1c53b349e72d3fa8a271c18a02d28332a3d75aff9fef04",
        "f3ac0cdd7240ae00ceae3609eea92c8f748c82bb761e263d75baef5d34d13373",
    ),
    (
        "0009-keep-a-folder-usable-after-a-power-cut-fat.patch",
        "src/FatLib/FatFileLFN.cpp",
        "e7a13328625505c5f2c18279087a36d90b308bc7c97513371a6ce14884026be2",
        "5234156bd93468ac49f84f5eb7ad6efb06c9e3b35b0615af73fc702a97b188cb",
    ),
    (
        "0010-free-clusters-that-are-free-exfat.patch",
        "src/ExFatLib/ExFatPartition.cpp",
        "50f5d03be0f0f6c282bbbecd5b1d20c76c1ee095850c057394e977689f77aa3b",
        "c0606feb1e129e7252dd1827872041bab6caa5d5e05426c7a50f67c4c401f2bb",
    ),
    (
        "0011-keep-a-folder-usable-after-a-power-cut-exfat.patch",
        "src/ExFatLib/ExFatFile.cpp",
        "ebcdb4c15e9200caf15a93095a37428d987e96da0f85733104550373ce6f0aa0",
        "8c23e5064af7f6d08d74dce2993a9fa95a4c8a74dc1a7a646dc3e0fc38ff1087",
    ),
    (
        "0012-an-entry-can-share-its-clusters.patch",
        "src/common/FsStructs.h",
        "e7f2f85ce6dfdc915fdb7cf558b6a404c20437d0475bc4a9f9f56d263011d1e4",
        "eb6ac39ee8b9f048ee3963d33c8075d9c407ca7ab85c7b910583ab291ef1b2dd",
    ),
)


def _fail(message):
    sys.stderr.write("ERROR: %s\n" % message)
    raise SystemExit(1)


def _sha256(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def _read_patch(name):
    with open(os.path.join(PATCH_DIR, name), "rb") as f:
        return f.read().replace(b"\r\n", b"\n")


def _git_apply(sdfat_dir, patch_text, *args):
    git_env = dict(os.environ)
    # A wrapper or hook could otherwise point git at another repository or inject config.
    for key in ("GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE",
                "GIT_CONFIG_PARAMETERS", "GIT_CONFIG_COUNT"):
        git_env.pop(key, None)
    git_env.update(
        # .pio/libdeps lives inside this project's work tree. Without the ceiling, git
        # would run as that repo and take its config and attributes along.
        GIT_CEILING_DIRECTORIES=os.path.dirname(os.path.abspath(sdfat_dir)),
        GIT_CONFIG_NOSYSTEM="1",
        GIT_CONFIG_GLOBAL=os.devnull,
    )
    return subprocess.run(
        ["git", "-c", "core.autocrlf=false", "apply"] + list(args) + ["-"],
        cwd=sdfat_dir,
        env=git_env,
        input=patch_text,
        capture_output=True,
    )


def _check_patch_set():
    if not os.path.isdir(PATCH_DIR):
        _fail("SdFat patches missing -- aborting build (expected directory %s)" % PATCH_DIR)
    found = sorted(n for n in os.listdir(PATCH_DIR) if n.endswith(".patch"))
    expected = sorted(p[0] for p in PATCHES)
    if found != expected:
        _fail(
            "%s holds %s, but patch_sdfat.py has reviewed hashes for %s. A patch needs an "
            "entry in PATCHES before it can be applied." % (PATCH_DIR, found, expected)
        )


def patch_sdfat(sdfat_dir):
    """Bring one SdFat copy to the patched state, or fail before writing anything."""
    properties = os.path.join(sdfat_dir, "library.properties")
    if not os.path.isfile(properties):
        _fail("%s is not an SdFat library (no library.properties)" % sdfat_dir)
    with open(properties, encoding="utf-8", errors="replace") as f:
        if ("version=" + SDFAT_VERSION) not in f.read().splitlines():
            _fail(
                "%s is not SdFat %s, the release scripts/sdfat_patches/ was reviewed "
                "against. Check the greiman/SdFat pin in platformio.ini."
                % (sdfat_dir, SDFAT_VERSION)
            )

    pending = []
    for name, relative, upstream_sha, patched_sha in PATCHES:
        target = os.path.join(sdfat_dir, relative)
        if not os.path.isfile(target):
            _fail("SdFat patch %s: %s is missing from %s" % (name, relative, sdfat_dir))
        current = _sha256(target)
        if current == patched_sha:
            continue
        if current != upstream_sha:
            _fail(
                "SdFat patch %s: %s is neither SdFat %s's file nor the patched one "
                "(sha256 %s). Delete %s and rebuild to re-download it."
                % (name, relative, SDFAT_VERSION, current, sdfat_dir)
            )
        patch_text = _read_patch(name)
        result = _git_apply(sdfat_dir, patch_text, "--check")
        if result.returncode != 0:
            _fail(
                "SdFat patch %s does not apply cleanly to %s:\n%s"
                % (name, sdfat_dir, result.stderr.decode("utf-8", "replace"))
            )
        pending.append((name, target, patched_sha, patch_text))

    for name, target, patched_sha, patch_text in pending:
        result = _git_apply(sdfat_dir, patch_text)
        if result.returncode != 0:
            _fail("SdFat patch %s failed:\n%s"
                  % (name, result.stderr.decode("utf-8", "replace")))
        if _sha256(target) != patched_sha:
            _fail(
                "SdFat patch %s left %s with unexpected bytes (a line-ending rewrite?). "
                "Delete %s and rebuild." % (name, target, sdfat_dir)
            )
        print("Applied SdFat patch: %s (%s)" % (name, sdfat_dir))


def _pio_targets():
    # `pio run -t clean` runs pre: hooks without installing dependencies first, and
    # compiles nothing, so a fresh checkout has no copy yet and needs none.
    if PIO_ENV.IsCleanTarget():
        return []
    libdeps = os.path.join(PIO_ENV.subst("$PROJECT_LIBDEPS_DIR"), PIO_ENV["PIOENV"])
    copies = []
    if os.path.isdir(libdeps):
        copies = sorted(n for n in os.listdir(libdeps)
                        if n == "SdFat" or n.startswith("SdFat@"))
    if len(copies) > 1:
        _fail(
            "%s holds more than one SdFat (%s), so which one gets compiled is up to the "
            "dependency finder. Delete them and rebuild; the pin installs a single copy."
            % (libdeps, ", ".join(copies))
        )
    if not copies:
        # env:bench trims lib_deps to SaxParser, so it legitimately has no SdFat. An env
        # that pins SdFat but has no copy would build an unpatched one from elsewhere.
        lib_deps = PIO_ENV.GetProjectOption("lib_deps", [])
        if any("greiman/sdfat" in dep.lower() for dep in lib_deps):
            _fail("platformio.ini pins greiman/SdFat, but %s has no copy of it" % libdeps)
        return []
    return [os.path.join(libdeps, copies[0])]


def _standalone_targets(argv):
    if argv:
        return [os.path.abspath(path) for path in argv]
    return sorted(glob.glob(os.path.join(PROJECT_DIR, ".pio", "libdeps", "*", "SdFat")))


def main():
    _check_patch_set()
    targets = _pio_targets() if PIO_ENV is not None else _standalone_targets(sys.argv[1:])
    for sdfat_dir in targets:
        patch_sdfat(sdfat_dir)


main()
