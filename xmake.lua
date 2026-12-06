-- include subprojects
includes("lib/commonlibf4")

-- set project constants
set_project("GLXRM_NoExperience")
set_version("2.3.0")
set_license("GPL-3.0")
set_languages("c++23")
set_warnings("allextra")

add_requires("minhook")

-- add common rules
add_rules("mode.debug", "mode.releasedbg")
add_rules("plugin.vsxmake.autoupdate")

-- define targets
target("GLXRM_NoExperience")
    add_rules("commonlibf4.plugin", {
        name = "GLXRM_NoExperience",
        author = "GLXRM",
        description = "Blocks chosen sources of player experience"
    })

    add_packages("minhook")

    -- add src files
    add_files("src/**.cpp")
    add_headerfiles("src/**.h")
    add_includedirs("src")
    set_pcxxheader("src/pch.h")
