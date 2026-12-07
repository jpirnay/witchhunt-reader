"""Link-time optimisation for the firmware: the link side of scripts/lto.py. docs/design/lto.md has the details.

A post: script, because the framework's builder writes LINKFLAGS after the pre: scripts have run.

- The framework links with -fno-lto. GCC's driver passes the LTO plugin to the linker only when -fno-lto is nowhere
  on the command line, whatever comes after it; without the plugin every bytecode object fails with "plugin needed
  to handle lto object". So it goes.
- The link-time compile emits the firmware's code, so it repeats the compile's code-generation flags: -Os, the section
  flags --gc-sections works on, -fno-jump-tables and the rest of the framework's set, the -m target flags, and -g.
  Without -g there the image keeps no line table for any LTO-compiled function, and a backtrace no longer decodes
  (addr2line printed "??:?" for every one in the first probe).
"""

LTO_CONTROL = ("-flto", "-fno-lto", "-ffat-lto-objects", "-fno-fat-lto-objects")


def is_link_codegen_flag(flag):
    """True for a compile flag the link-time compile needs: -O*, -f*, -m* and -g*, but not the LTO switches and not
    the diagnostics options."""
    if not isinstance(flag, str) or not flag.startswith(("-O", "-f", "-m", "-g")):
        return False
    return not flag.startswith(LTO_CONTROL) and not flag.startswith("-fdiagnostics")


def link_flags(linkflags, ccflags, lto_flag):
    flags = [f for f in linkflags if str(f) != "-fno-lto"]
    codegen = [f for f in ccflags if is_link_codegen_flag(f)]
    return flags + [lto_flag] + [f for f in codegen if f not in flags]


try:
    Import("env")  # noqa: F821 -- provided by PlatformIO
except NameError:
    env = None

if (
    env is not None
    and env.GetProjectOption("custom_lto", "no").strip().lower() in ("yes", "true", "1", "on")
    and env.get("ARDUINO_LIB_COMPILE_FLAG") != "Build"
):
    env.Replace(LINKFLAGS=link_flags(env["LINKFLAGS"], env["CCFLAGS"], "-flto=auto"))
