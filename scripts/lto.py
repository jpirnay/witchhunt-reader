"""Link-time optimisation for the firmware: the compile side. docs/design/lto.md has the measurements and the traps.

platformio.ini turns it on per env and names the libraries it leaves out:

    custom_lto = yes
    custom_lto_exclude =
      NimBLE-Arduino
      OtShaper

Everything PlatformIO compiles gets -flto=auto: the app, its libraries and the Arduino core sources. The framework's
prebuilt ESP-IDF archives are not recompiled, so they stay plain objects. With it comes -fconserve-stack: inlining
across files merges the frames of a call chain, and the loop task's deepest section build took 2,288 B more stack on
the X4 (2,904 B on the Murphy) without it, 240 B (316 B) more with it, for 15 KB of the 331 KB saved on the C3. Two
kinds of source differ:

- A source in an excluded library (a folder name in its path) compiles with -fno-lto and without -fconserve-stack,
  as it would with LTO off. Two reasons exist today.
  NimBLE-Arduino: the C3 envs redirect its allocators with -Wl,--wrap, and once LTO sees the wrapped function and
  its callers together it inlines past the wrapper; measured on the X4, 12,680 B of Bluetooth pool blocks (which
  live in the secondary framebuffer) were freed into the heap, and the next BLE:ON was refused. OtShaper: its hot
  path is IRAM_ATTR on the C3, and LTO inlined its flash helpers into it (+6,358 B of IRAM, which the C3 takes from
  the heap).
- A source in scripts/check_no_float.py's FLOAT_FREE also keeps its machine code (-ffat-lto-objects), which is what
  that check reads. Bytecode alone lists every header function the file could reach, used or not.

The link side is scripts/lto_link.py, a post: script. git_branch.py builds the objects of the sources that use its
version defines itself; it applies the same per-source flags through the env's CP_SOURCE_CCFLAGS, which this script
sets. That is why this script must be listed after git_branch.py: its middleware then sees those sources as objects
already built, and leaves them alone.
"""

import importlib.util
import os

LTO_COMPILE_FLAGS = ["-flto=auto", "-fconserve-stack"]


def option_enabled(value):
    return value.strip().lower() in ("yes", "true", "1", "on")


def option_names(value):
    return value.split()


def float_free_entries(project_dir):
    """FLOAT_FREE from scripts/check_no_float.py, so the two scripts cannot disagree on the list."""
    path = os.path.join(project_dir, "scripts", "check_no_float.py")
    spec = importlib.util.spec_from_file_location("check_no_float_list", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)  # outside SCons its Import("env") raises NameError, which it catches
    return list(module.FLOAT_FREE)


def is_float_free(relative_path, entries):
    """`relative_path` from the project root, with forward slashes; an entry ending in "/" takes a folder."""
    return any(relative_path.startswith(e) if e.endswith("/") else relative_path == e for e in entries)


def source_flags(path, project_dir, excluded, float_free, ccflags):
    """The CCFLAGS for one source, or None when the env's own apply. `path` is the source's real path."""
    if any(name in path.split(os.sep) for name in excluded):
        return [f for f in ccflags if f not in LTO_COMPILE_FLAGS] + ["-fno-lto"]
    relative = os.path.relpath(path, project_dir).replace(os.sep, "/")
    if is_float_free(relative, float_free):
        return list(ccflags) + ["-ffat-lto-objects"]
    return None


try:
    Import("env")  # noqa: F821 -- provided by PlatformIO
except NameError:
    env = None

# pioarduino's core rebuild runs the extra scripts too; it compiles the ESP-IDF itself, which stays out of LTO: its link
# has no LTO plugin. scripts/patch_pioarduino_cache.py says whether this run is one. ARDUINO_LIB_COMPILE_FLAG=Build,
# which the post: scripts read, comes too late for a pre: script.
if (
    env is not None
    and option_enabled(env.GetProjectOption("custom_lto", "no"))
    and not env.get("CP_REBUILDS_CORE")
):
    PROJECT_DIR = os.path.realpath(env.subst("$PROJECT_DIR"))
    EXCLUDED = option_names(env.GetProjectOption("custom_lto_exclude", ""))
    FLOAT_FREE = float_free_entries(PROJECT_DIR)

    def source_ccflags(node, ccflags):
        """CCFLAGS for `node` (a source node); the ones given when nothing changes. git_branch.py calls this too."""
        path = os.path.realpath(node.srcnode().get_abspath())
        flags = source_flags(path, PROJECT_DIR, EXCLUDED, FLOAT_FREE, ccflags)
        return ccflags if flags is None else flags

    def lto_sources(build_env, node):
        # A node git_branch.py turned into an object already went through source_ccflags there.
        if not hasattr(node, "srcnode"):
            return node
        path = os.path.realpath(node.srcnode().get_abspath())
        flags = source_flags(path, PROJECT_DIR, EXCLUDED, FLOAT_FREE, build_env["CCFLAGS"])
        return node if flags is None else build_env.Object(node, CCFLAGS=flags)

    env.Append(CCFLAGS=LTO_COMPILE_FLAGS)
    env.Replace(CP_SOURCE_CCFLAGS=source_ccflags)
    env.AddBuildMiddleware(lto_sources)
    print("lto: on, kept out: %s" % (", ".join(EXCLUDED) or "nothing"))
