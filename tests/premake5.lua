project "TrainingUndoTests"
    kind "ConsoleApp"
    cppdialect "C++17"
    dofile("../irrlicht/defines.lua")
    files { "training_undo_tests.cpp", "../gframe/training_duel.cpp", "../gframe/training_duel.h",
        "../gframe/replay.cpp", "../gframe/file_system.cpp", "../gframe/resource_manager.cpp" }
    includedirs { "../irrlicht/include", "../ocgcore", SQLITE_INCLUDE_DIR, LUA_INCLUDE_DIR, LZMA_INCLUDE_DIR }
    links { "ocgcore", "lua", "sqlite", "lzma", "irrlicht", "jpeg", "png", "zlib", "freetype" }
    filter "system:windows"
        links { "shell32", "opengl32", "gdi32", "winmm", "imm32" }
    filter {}
    filter "not action:vs*"
        cppdialect "C++17"
    filter {}

project "ResourceManagerTests"
    kind "ConsoleApp"
    cppdialect "C++17"
    files { "resource_manager_tests.cpp", "../gframe/resource_manager.cpp", "../gframe/resource_manager.h" }
    includedirs { "../irrlicht/include", SQLITE_INCLUDE_DIR }
    links { "irrlicht", "sqlite", "jpeg", "png", "zlib", "freetype" }
    dofile("../irrlicht/defines.lua")
    filter "system:windows"
        links { "opengl32", "gdi32", "winmm", "imm32" }
    filter {}

project "UiAppearanceTests"
    kind "ConsoleApp"
    cppdialect "C++17"
    files { "ui_appearance_tests.cpp", "../gframe/ui_appearance.cpp", "../gframe/ui_appearance.h", "../gframe/duel_view.h", "../gframe/materials.cpp", "../gframe/CGUITTFont.cpp" }
    includedirs { "../irrlicht/include", FREETYPE_INCLUDE_DIR }
    links { "irrlicht", "jpeg", "png", "zlib", "freetype" }
    dofile("../irrlicht/defines.lua")
    filter "system:windows"
        defines { "NOMINMAX=1", "WIN32_LEAN_AND_MEAN" }
        links { "opengl32", "gdi32", "winmm", "imm32" }
    filter {}

project "CardImageLoaderTests"
    kind "ConsoleApp"
    cppdialect "C++17"
    files { "card_image_loader_tests.cpp", "../gframe/card_image_loader.h", "../gframe/image_manager.cpp", "../gframe/image_utility.cpp", "../gframe/resource_manager.cpp" }
    includedirs { "../irrlicht/include", FREETYPE_INCLUDE_DIR, JPEG_INCLUDE_DIR, SQLITE_INCLUDE_DIR }
    links { "sqlite", "irrlicht", "jpeg", "png", "zlib", "freetype" }
    dofile("../irrlicht/defines.lua")
    filter "system:windows"
        defines { "NOMINMAX=1", "WIN32_LEAN_AND_MEAN" }
        links { "opengl32", "gdi32", "winmm", "imm32" }
    filter {}

project "VideoExportTests"
    kind "ConsoleApp"
    cppdialect "C++17"
    files { "video_export_tests.cpp", "../gframe/video_export.cpp", "../gframe/video_export.h" }
    filter "system:windows"
        defines { "NOMINMAX=1", "WIN32_LEAN_AND_MEAN" }
        links { "mfplat", "mfreadwrite", "mfuuid", "ole32", "advapi32", "uuid", "shell32", "user32" }
    filter {}
