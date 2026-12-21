includes("deps/Linc/linc-targets.lua")

set_policy("network.mode", "private")
set_policy("build.ccache", false)
set_toolchains("clang")
set_toolset("cc", "clang")
set_toolset("ld", "clang")

add_rules("mode.debug", "mode.release")
add_cflags("-std=gnu23", "-Wall", "-Wextra")

if is_mode("debug") then
    set_symbols("debug")
    set_optimize("none")
elseif is_mode("release") then
    set_symbols("none")
    set_optimize("faster")
end

add_rules("plugin.compile_commands.autoupdate", { outputdir = "." })
add_defines("_GNU_SOURCE")
add_requires("unibilium", { system = true })

target("launch_seashell")
    set_kind("binary")
    set_default(false)
    set_targetdir("test/manual/")
    add_files("test/manual/launch_seashell.c")

target("sea")
    set_kind("binary")
    set_targetdir(".")
    set_default(false)

    add_deps(linc_targets)
    add_packages("unibilium")
    add_ldflags("-rdynamic")
    add_includedirs("deps/Printty/include")
    add_files("src/*.c", "deps/Printty/src/*.c")

-- TESTING --

local test_bins = {
    "change_tio", "interrupt_me", "self_kill", "write_sleep", "fill_pipe"
}

for _, name in ipairs(test_bins) do
    target(name)
        set_kind("binary")
        set_default(false)
        set_targetdir("test/pty/test_bins")

        add_files("test/pty/test_bins/" .. name .. ".c")
end

target("pty_test")
    set_kind("binary")
    set_targetdir(".")

    add_deps(test_bins, { inherit = false })
    add_deps("sea", { inherit = false })
    add_deps("launch_seashell", { inherit = false })
    add_deps(linc_targets)
    add_syslinks("ncursesw", "vterm", "m")
    add_defines(
        "UNITY_FIXTURE_NO_EXTRAS",
        "UNITY_OUTPUT_COLOR",
        "UNITY_INCLUDE_CONFIG_H",
        "UNITY_REPEAT_TEST_NAME"
    )
    add_includedirs("test/pty", "deps/unity")
    add_files("test/pty/*.c", "deps/unity/*.c")

target("unit_lexer")
    set_kind("binary")
    set_targetdir(".")
    add_deps(linc_targets)
    add_includedirs("test/unit", "deps/unity")
    add_cflags("-iquotesrc")
    add_defines("UNITY_OUTPUT_COLOR")
    add_files(
        "src/lexer.c",
        "src/utils.c",
        "test/unit/test_lexer.c",
        "deps/unity/unity.c"
    )
    on_run(function(target)
        os.runv(target:targetfile(), {})
        print("UNIT TEST LEXER\n\27[42mOK\27[0m")
    end)

target("unit_test_lexer")
    set_kind("binary")
    set_targetdir(".")
    add_deps(linc_targets)
    add_includedirs("test/unit", "deps/unity")
    add_cflags("-iquotesrc")
    add_defines("UNITY_OUTPUT_COLOR")
    add_files(
        "src/lexer.c",
        "src/utils.c",
        "test/unit/test_lex.c",
        "deps/unity/unity.c"
    )
    on_run(function(target)
        os.runv(target:targetfile(), {})
        print("UNIT TEST LEXER\n\27[42mOK\27[0m")
    end)

target("unit_test_parser")
    set_kind("binary")
    set_targetdir(".")
    add_deps(linc_targets)
    add_includedirs("test/unit", "deps/unity")
    add_cflags("-iquotesrc")
    add_defines("UNITY_OUTPUT_COLOR")
    add_files(
        "src/parser.c",
        "src/utils.c",
        "src/arena.c",
        "src/map.c",
        "src/ast.c",
        "src/lexer.c",
        "test/unit/test_parse.c",
        "deps/unity/unity.c"
    )
    on_run(function(target)
        os.runv(target:targetfile(), {})
        print("UNIT TEST PARSER\n\27[42mOK\27[0m")
    end)

target("script_test.sh")
    set_kind("phony")
    on_run(function (target)
        os.exec("./script_test.sh")
    end)
