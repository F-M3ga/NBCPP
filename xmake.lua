-- NBCPP - NPC Body and Collision Physics Presets
includes("lib/commonlibsse-ng")

set_project("NBCPP")
set_version("1.1.0")
set_license("MIT")
set_languages("c++23")

add_rules("mode.debug", "mode.releasedbg")

target("NBCPP")
    add_rules("commonlibsse-ng.plugin", {
        name = "NBCPP",
        author = "F-M3ga",
        description = "NPC Body and Collision Physics Presets - per-NPC and rule based CBPC, collision and SMP presets"
    })

    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", "_SILENCE_ALL_CXX17_DEPRECATION_WARNINGS")
    add_files("*.cpp")
    add_headerfiles("*.h")
    add_includedirs(".")
    set_pcxxheader("pch.h")
