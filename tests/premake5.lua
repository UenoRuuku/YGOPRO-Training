project "TrainingUndoTests"
    kind "ConsoleApp"
    files { "training_undo_tests.cpp", "../gframe/training_duel.cpp", "../gframe/training_duel.h",
        "../gframe/replay.cpp", "../gframe/file_system.cpp" }
    includedirs { "../ocgcore", SQLITE_INCLUDE_DIR, LUA_INCLUDE_DIR, LZMA_INCLUDE_DIR }
    links { "ocgcore", "lua", "sqlite", "lzma" }
    filter "system:windows"
        links { "shell32" }
    filter {}
    filter "not action:vs*"
        cppdialect "C++14"
    filter {}
