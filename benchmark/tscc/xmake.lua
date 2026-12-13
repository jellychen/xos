target("tscc-probe")
    set_kind("binary")
    set_exceptions("cxx")
    add_deps("tscc")
    add_files("probe.cc")
target_end()

target("tscc-test")
    set_kind("phony")
    add_deps("tscc-probe")
    on_run(function (target)
        os.execv("node", {path.join(os.projectdir(), "benchmark/tscc/frontend.mjs"),
            path.absolute(target:dep("tscc-probe"):targetfile())})
    end)
target_end()

target("tscc-storage")
    set_kind("binary")
    add_deps("tscc")
    add_files("storage.cc")
target_end()

target("tscc-official")
    set_kind("phony")
    add_deps("tscc-probe")
    on_run(function (target)
        local runner = assert(os.getenv("TSCC_RUNNER"), "Set TSCC_RUNNER to the official test binary")
        local report = assert(os.getenv("TSCC_REPORT"), "Set TSCC_REPORT to an output CSV path")
        local probe = path.absolute(target:dep("tscc-probe"):targetfile())
        os.execv(runner, {"-test.run", "^TestOfficial$", "-test.v"}, {
            envs = {TSCC_PROBE = probe, TSCC_REPORT = report}
        })
    end)
target_end()
