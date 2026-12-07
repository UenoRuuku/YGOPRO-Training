project "TrainingUndoTests"
    kind "ConsoleApp"
    files { "training_undo_tests.cpp", "../gframe/training_duel.cpp", "../gframe/training_duel.h" }
    includedirs { "../ocgcore", SQLITE_INCLUDE_DIR, LUA_INCLUDE_DIR }
    links { "ocgcore", "lua", "sqlite" }
    filter "not action:vs*"
        cppdialect "C++14"
    filter {}
