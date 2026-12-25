supported_platforms = ["windows", "osx", "x11", "server", "android", "haiku", "javascript", "iphone", "switch"]


def can_build(env, platform):
    return not env["arch"].startswith("rv")


def configure(env):
    platform = env["platform"]

    if platform not in supported_platforms:
        raise RuntimeError("This module does not currently support building for this platform")

    env.use_ptrcall = True
    env.add_module_version_string("mono")

    from SCons.Script import BoolVariable, PathVariable, Variables, Help

    if platform == "switch":
        configure_switch(env)
        return

    default_mono_static = platform in ["iphone", "javascript"]
    default_mono_bundles_zlib = platform in ["javascript"]

    envvars = Variables()
    envvars.Add(
        PathVariable(
            "mono_prefix",
            "Path to the Mono installation directory for the target platform and architecture",
            "",
            PathVariable.PathAccept,
        )
    )
    envvars.Add(
        PathVariable(
            "mono_bcl",
            "Path to a custom Mono BCL (Base Class Library) directory for the target platform",
            "",
            PathVariable.PathAccept,
        )
    )
    envvars.Add(BoolVariable("mono_static", "Statically link Mono", default_mono_static))
    envvars.Add(BoolVariable("mono_glue", "Build with the Mono glue sources", True))
    envvars.Add(BoolVariable("build_cil", "Build C# solutions", True))
    envvars.Add(
        BoolVariable("copy_mono_root", "Make a copy of the Mono installation directory to bundle with the editor", True)
    )

    # TODO: It would be great if this could be detected automatically instead
    envvars.Add(
        BoolVariable(
            "mono_bundles_zlib", "Specify if the Mono runtime was built with bundled zlib", default_mono_bundles_zlib
        )
    )

    envvars.Update(env)
    Help(envvars.GenerateHelpText(env))

    if env["mono_bundles_zlib"]:
        # Mono may come with zlib bundled for WASM or on newer version when built with MinGW.
        print("This Mono runtime comes with zlib bundled. Disabling 'builtin_zlib'...")
        env["builtin_zlib"] = False
        thirdparty_zlib_dir = "#thirdparty/zlib/"
        env.Prepend(CPPPATH=[thirdparty_zlib_dir])


def get_doc_classes():
    return [
        "CSharpScript",
        "GodotSharp",
    ]


def get_doc_path():
    return "doc_classes"


def is_enabled():
    # The module is disabled by default. Use module_mono_enabled=yes to enable it.
    return False


def configure_switch(env):
    # The .NET 9 Mono runtime from mono-nx, statically linked; see
    # platform/switch/switch_dotnet.cpp. Same libraries as the Godot 4 port.
    import os
    import sys

    from SCons.Script import BoolVariable, Dir, Help, Variables

    envvars = Variables()
    envvars.Add("mono_nx_root", "Path to the mono-nx checkout (Switch C# support)", "../mono-nx")
    envvars.Add(BoolVariable("mono_glue", "Build with the Mono glue sources", True))
    envvars.Update(env)
    Help(envvars.GenerateHelpText(env))

    root = os.path.normpath(os.path.join(Dir("#").abspath, env["mono_nx_root"]))
    art = root + "/dotnet_runtime/artifacts"
    for cfg in ("Release", "Debug"):
        if os.path.isdir(art + "/obj/mono/libnx.arm64." + cfg + "/out/lib"):
            break
    else:
        print("module_mono_enabled=yes needs mono-nx with its SDK unpacked in " + root + ". Set mono_nx_root=<path>.")
        sys.exit(255)

    env["switch_dotnet"] = True
    env["mono_nx_root_abs"] = root
    env["mono_nx_include"] = art + "/bin/mono/libnx.arm64." + cfg + "/include/mono-2.0"

    mono_lib = art + "/obj/mono/libnx.arm64." + cfg + "/out/lib/"
    native_lib = art + "/bin/native/net9.0-libnx-" + cfg + "-arm64/"
    icu_lib = root + "/icu/libnx/lib/"
    libs = [
        native_lib + "libSystem.IO.Compression.Native.a",
        native_lib + "libSystem.Globalization.Native.a",
        native_lib + "libSystem.Native.a",
        icu_lib + "libicui18n.a",
        icu_lib + "libicuuc.a",
        icu_lib + "libicudata.a",
        mono_lib + "libmonosgen-2.0.a",
        mono_lib + "libmono-component-debugger-stub-static.a",
        mono_lib + "libmono-component-diagnostics_tracing-stub-static.a",
        mono_lib + "libmono-component-hot_reload-stub-static.a",
        mono_lib + "libmono-component-marshal-ilgen-static.a",
        art + "/obj/mono/libnx.arm64." + cfg + "/_deps/fetchzlibng-build/libz.a",
    ]
    for lib in libs:
        if not os.path.isfile(lib):
            print("mono-nx library missing: " + lib)
            sys.exit(255)
    # Before -lnx (single-pass linker): they call into libnx/newlib.
    env.Prepend(LIBS=[env.File(lib) for lib in libs])
    print("Switch: C# enabled with mono-nx (" + cfg + " runtime) from " + root)
