cmake_minimum_required(VERSION 3.22)
project(tinta VERSION 4.3.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

include(CTest)

# Build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Compiler flags
option(TINTA_LTO "Enable whole-program optimization (/GL + /LTCG) for tinta Release builds" ON)
set(TINTA_PGO "" CACHE STRING "Profile-Guided Optimization mode for tinta Release builds (OFF, GEN, USE)")
# The released exe runs wherever 64-bit Windows 10 does, and that includes
# processors without SSE4 (a Phenom II, an Athlon II): the default asks for
# no more than x64 itself has. A build for one's own machine may ask for more.
set(TINTA_ARCH "SSE2" CACHE STRING "Minimum x64 instruction set for MSVC Release builds (SSE2, SSE4.2, AVX, AVX2)")

if(MSVC)
    # No dynamic_cast/typeid anywhere in the tree; disabling RTTI strips
    # type descriptors and COL tables from .rdata.
    string(REGEX REPLACE "(^| )/GR( |$)" " " CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    # Per-file Release optimization is set below (/O1 /Ob1 for cold modules, /O2 /Ob3 for hot paths).
    string(REGEX REPLACE "(^| )/O2( |$)" " " CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
    string(REGEX REPLACE "(^| )/Ob2( |$)" " " CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
    string(REGEX REPLACE "(^| )/Ob2( |$)" " " CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}")
    add_compile_options(
        /W4
        $<$<COMPILE_LANGUAGE:CXX>:/GR->
        $<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:CXX>>:/Zc:inline>
        $<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:CXX>>:/Zc:throwingNew>
        $<$<CONFIG:Release>:/Gy>
        $<$<CONFIG:Release>:/Gw>
        $<$<CONFIG:Release>:/GF>
        $<$<CONFIG:Release>:/Oi>
        $<$<CONFIG:Release>:/fp:contract>
    )
    string(TOUPPER "${TINTA_ARCH}" _tinta_arch)
    if(NOT CMAKE_GENERATOR_PLATFORM STREQUAL "ARM64" AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|aarch64)$")
        if(_tinta_arch STREQUAL "SSE4.2" AND MSVC_VERSION GREATER_EQUAL 1939)
            # x86-64-v2, by request only: hardware ROUNDSS/ROUNDSD, POPCNT, and SSE4.2 vector ops
            add_compile_options($<$<CONFIG:Release>:/arch:SSE4.2>)
        elseif(_tinta_arch MATCHES "^(AVX|AVX2|AVX512)$")
            add_compile_options($<$<CONFIG:Release>:/arch:${_tinta_arch}>)
        endif()
    endif()
    add_link_options(
        $<$<CONFIG:Release>:/INCREMENTAL:NO>
        $<$<CONFIG:Release>:/OPT:REF>
        $<$<CONFIG:Release>:/OPT:ICF=5>
        $<$<CONFIG:Release>:/RELEASE>
    )
    add_compile_definitions(NOMINMAX _CRT_SECURE_NO_WARNINGS)
    # Static CRT: the exe must run on clean Windows installs without the
    # VC++ redistributable (costs ~250 KB, keeps the single-file promise)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# MD4C markdown parser: fetched, then built here from a copy with two rules
# changed (below). Its own CMakeLists is left out: no CMakeLists in the
# subdirectory named means fetched and not added.
include(FetchContent)
FetchContent_Declare(
    md4c
    GIT_REPOSITORY https://github.com/mity/md4c.git
    GIT_TAG 729e6b8b320caa96328968ab27d7db2235e4fb47  # release-0.5.2, pinned by commit
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR built-by-tinta
)
FetchContent_MakeAvailable(md4c)
add_subdirectory(cmake/regex)

# A closing $ may be followed by a letter, as pandoc reads it: $50\,\mu$m
# closes after \mu (#314). md4c wanted a space or punctuation after it and
# ran the span on to the next $. A digit after it still leaves it open
# ($5 and $6), and so does a space before it ($name and $amount). The copy
# is written again when md4c changes; one without the rule stops here.
file(READ "${md4c_SOURCE_DIR}/src/md4c.c" MD4C_SOURCE)
set(MD4C_CLOSER "if(tmp < line->end  &&  !ISUNICODEWHITESPACE(tmp)  &&  !ISUNICODEPUNCT(tmp))")
string(FIND "${MD4C_SOURCE}" "${MD4C_CLOSER}" MD4C_CLOSER_AT)
if(MD4C_CLOSER_AT EQUAL -1)
    message(FATAL_ERROR "md4c: the closing $ rule Tinta changes is not in ${md4c_SOURCE_DIR}/src/md4c.c")
endif()
string(REPLACE "${MD4C_CLOSER}"
    "if(tmp < line->end  &&  !ISUNICODEWHITESPACE(tmp)  &&  !ISUNICODEPUNCT(tmp)  &&  (ISDIGIT(tmp)  ||  off == line->beg  ||  ISUNICODEWHITESPACEBEFORE(off)))"
    MD4C_SOURCE "${MD4C_SOURCE}")
# CJK-aware emphasis (#360). Keep md4c's normal pairing and
# whitespace rules. Only ambiguous asterisk runs need the extra check.
set(MD4C_MARKS "static int\nmd_collect_marks(")
set(MD4C_EMPH_CLOSE "if(left_level > 0  &&  left_level >= right_level)")
string(FIND "${MD4C_SOURCE}" "${MD4C_MARKS}" MD4C_MARKS_AT)
string(FIND "${MD4C_SOURCE}" "${MD4C_EMPH_CLOSE}" MD4C_EMPH_AT)
if(MD4C_MARKS_AT EQUAL -1 OR MD4C_EMPH_AT EQUAL -1)
    message(FATAL_ERROR "md4c emphasis delimiter analysis changed")
endif()
string(REPLACE "${MD4C_MARKS}" "#include \"md4c_emphasis.h\"\n\n${MD4C_MARKS}"
    MD4C_SOURCE "${MD4C_SOURCE}")
set(MD4C_EMPH_EXTRA [=[if(ch == _T('*') && left_level && right_level && left_level != right_level &&
                       tinta_cjk_boundary(ctx, line->beg, off, tmp, line->end))
                        left_level = right_level = 2;]=])
string(REPLACE "${MD4C_EMPH_CLOSE}" "${MD4C_EMPH_EXTRA}\n                    ${MD4C_EMPH_CLOSE}"
    MD4C_SOURCE "${MD4C_SOURCE}")
set(MD4C_COPY "${CMAKE_CURRENT_BINARY_DIR}/md4c-tinta/md4c.c")
set(MD4C_WRITTEN "")
if(EXISTS "${MD4C_COPY}")
    file(READ "${MD4C_COPY}" MD4C_WRITTEN)
endif()
if(NOT MD4C_WRITTEN STREQUAL MD4C_SOURCE)
    file(WRITE "${MD4C_COPY}" "${MD4C_SOURCE}")
endif()
# entity.c is md4c's HTML5 table of named character references (&emsp;
# &copy; &rarr; ...), which markdown.cpp decodes with (#352)
add_library(md4c STATIC "${MD4C_COPY}" "${md4c_SOURCE_DIR}/src/entity.c")
target_include_directories(md4c PRIVATE src PUBLIC "${md4c_SOURCE_DIR}/src")
target_compile_definitions(md4c PRIVATE MD4C_USE_UTF8)
# The warning level md4c builds itself at, plus aggressive Release inlining
target_compile_options(md4c PRIVATE
    $<$<C_COMPILER_ID:MSVC>:/W3>
    $<$<AND:$<C_COMPILER_ID:MSVC>,$<CONFIG:Release>>:/Ot>
    $<$<AND:$<C_COMPILER_ID:MSVC>,$<CONFIG:Release>>:/Ob3>)

# Scholar (docs/specs/scholar.md): every target that parses documents
# through document.cpp needs these
set(SCHOLAR_SOURCES
    src/scholar.cpp
    src/csl_bundle.cpp
    src/bib.cpp
    src/cite.cpp
    src/json.cpp
    src/yaml.cpp
    src/xml.cpp
    src/csl_text.cpp
    src/csl_style.cpp
    src/csl_render.cpp
    src/csl_process.cpp
)

# Themes and CSS themes (docs/specs/theming.md): every target that builds
# themes.cpp needs the engine and the compiler with it
set(THEME_SOURCES
    src/themes.cpp
    src/themes_css.cpp
    src/page_style.cpp
    src/font_faces.cpp
    src/css.cpp
    src/css_values.cpp
    src/css_props.cpp
    src/css_parse.cpp
    src/css_cascade.cpp
    src/css_import.cpp
)

# Source files
set(SOURCES
    ${SCHOLAR_SOURCES}
    src/main_d2d.cpp
    src/markdown.cpp src/footnotes.cpp
    ${THEME_SOURCES}
    src/settings.cpp
    src/updates.cpp
    src/keymap.cpp
    src/config_dir.cpp
    src/signals.cpp
    src/tableedit.cpp
    src/d2d_init.cpp
    src/gdi_frame1.cpp
    src/syntax.cpp
    src/syntax_extended.cpp
    src/utils.cpp
    src/search.cpp
    src/search_input.cpp
    src/search_panel.cpp
    src/render.cpp
    src/image_loader.cpp
    src/file_utils.cpp
    src/overlays.cpp
    src/frontmatter_ui.cpp
    src/sidepanels.cpp
    src/context_menu.cpp
    src/input.cpp
    src/touch.cpp
    src/touch_selection.cpp
    src/autoscroll.cpp
    src/editor.cpp
    src/mermaid.cpp
    src/mermaid_ext.cpp
    src/mermaid_seq.cpp
    src/mermaid_pie.cpp
    src/mermaid_uml.cpp
    src/mermaid_git.cpp
    src/mermaid_gantt.cpp
    src/mermaid_charts.cpp
    src/mermaid_narrative.cpp
    src/mermaid_grid.cpp
    src/mermaid_charts2.cpp
    src/mermaid_block.cpp
    src/mermaid_c4.cpp
    src/document.cpp src/frontmatter.cpp
    src/inline_style.cpp
    src/print.cpp
    src/inspector.cpp
    src/paper.cpp
    src/i18n.cpp
    src/selection.cpp
    src/math_render.cpp
    src/math_parser.cpp
    src/math_macros.cpp
    src/tabs.cpp
    src/export_html.cpp
    src/export_docx.cpp
    src/annotations.cpp
    src/drafts.cpp
    src/startpage.cpp
    src/editrail.cpp
    src/folding.cpp
    src/pandoc.cpp
    src/plantuml.cpp
    src/plantuml_queue.cpp
    src/plantuml_app.cpp
    src/wordcount.cpp
    src/sheet_model.cpp
    src/sheet_doc.cpp
    src/sheet_render.cpp
    src/sheet_input.cpp
    src/live_text.cpp
    src/live_draw.cpp
    src/live_menu.cpp
    src/live_editor.cpp
    src/source_style.cpp
    src/ui_paint.cpp
    src/zotero.cpp
    src/timestamp.cpp
    src/command_line.cpp
)

if(MSVC)
    # Optimize cold feature modules for minimal code size (/O1 /Ob1) to shrink
    # the executable image, cold-start page faults, and I-cache footprint while
    # keeping startup, parsing, CSS cascade, layout, rendering, and source
    # editing hot paths at maximum speed (/O2 /Ot /Ob3).
    set(COLD_SOURCES
        src/csl_bundle.cpp src/bib.cpp src/cite.cpp src/json.cpp src/xml.cpp
        src/csl_text.cpp src/csl_style.cpp src/csl_render.cpp src/csl_process.cpp
        src/font_faces.cpp src/css_import.cpp
        src/keymap.cpp src/config_dir.cpp src/signals.cpp
        src/tableedit.cpp src/search.cpp src/search_input.cpp src/search_panel.cpp
        src/image_loader.cpp src/file_utils.cpp src/overlays.cpp
        src/frontmatter_ui.cpp src/sidepanels.cpp src/context_menu.cpp
        src/input.cpp src/touch.cpp src/touch_selection.cpp src/autoscroll.cpp
        src/mermaid.cpp src/mermaid_ext.cpp src/mermaid_seq.cpp src/mermaid_pie.cpp
        src/mermaid_uml.cpp src/mermaid_git.cpp src/mermaid_gantt.cpp
        src/mermaid_charts.cpp src/mermaid_narrative.cpp src/mermaid_grid.cpp
        src/mermaid_charts2.cpp src/mermaid_block.cpp src/mermaid_c4.cpp
        src/inline_style.cpp src/print.cpp src/inspector.cpp src/paper.cpp src/i18n.cpp
        src/selection.cpp src/math_render.cpp src/math_parser.cpp src/math_macros.cpp
        src/tabs.cpp src/export_html.cpp src/export_docx.cpp
        src/annotations.cpp src/drafts.cpp src/editrail.cpp src/folding.cpp
        src/pandoc.cpp src/plantuml.cpp src/plantuml_queue.cpp src/plantuml_app.cpp
        src/wordcount.cpp
        src/sheet_model.cpp src/sheet_doc.cpp src/sheet_render.cpp src/sheet_input.cpp
        src/live_text.cpp src/live_draw.cpp src/live_menu.cpp src/live_editor.cpp
        src/source_style.cpp src/zotero.cpp src/timestamp.cpp
    )
    set(HOT_SOURCES ${SOURCES})
    list(REMOVE_ITEM HOT_SOURCES ${COLD_SOURCES})
    set_source_files_properties(${COLD_SOURCES} PROPERTIES
        COMPILE_OPTIONS "$<$<CONFIG:Release>:/O1>;$<$<CONFIG:Release>:/Ob1>")
    set_source_files_properties(${HOT_SOURCES} PROPERTIES
        COMPILE_OPTIONS "$<$<CONFIG:Release>:/O2>;$<$<CONFIG:Release>:/Ot>;$<$<CONFIG:Release>:/Ob3>")
endif()

set(HEADERS
    include/markdown.h
    include/types.h
    include/app.h
    include/settings.h
    include/keymap.h
    include/timestamp.h
    include/d2d_init.h
    include/gdi_frame1.h
    include/syntax.h
    include/utils.h
    include/search.h
    include/search_panel.h
    include/render.h
    include/image_loader.h
    include/file_utils.h
    include/overlays.h
    include/input.h
    include/touch.h
    include/autoscroll.h
    include/editor.h
    include/mermaid.h
    include/mermaid_ext.h
    include/document.h
    include/inline_style.h
    include/print.h
    include/inspector.h
    include/paper.h
    include/i18n.h
    include/selection.h
    include/math_render.h
    include/plantuml.h
    include/plantuml_queue.h
    include/plantuml_app.h
    include/wordcount.h
    include/scholar.h
    include/css.h
    include/themes_css.h
    include/sheet.h
    include/sheet_ui.h
    include/zotero.h
    include/command_line.h
)

# Citation styles and locales Tinta ships (resources/csl, docs/specs/scholar.md):
# tools/csl_pack strips and compresses each at build time; they go into the
# executable as RCDATA, and csl_bundle.cpp finds them by name through the
# generated csl_bundle.inc
add_executable(csl_pack tools/csl_pack.cpp)
target_link_libraries(csl_pack PRIVATE cabinet)
target_compile_options(csl_pack PRIVATE $<$<AND:$<CXX_COMPILER_ID:MSVC>,$<CONFIG:Release>>:/O2>)
set(CSL_BUNDLE apa chicago-author-date ieee nature
    china-national-standard-gb-t-7714-2015-numeric locales-en-US locales-zh-CN)
# The ten built-in themes are CSS files (resources/themes). Their text is
# compiled into the executable, in the order of the theme chooser, five
# light and five dark, and read into a theme when one is first asked for
# (themes.cpp). A changed file configures the build again
set(BUILTIN_THEMES Paper Sakura Arctic Meadow Dusk Midnight Dracula Forest Ember Abyss)
set(THEMES_DIR "${CMAKE_CURRENT_BINARY_DIR}/themes")
file(MAKE_DIRECTORY "${THEMES_DIR}")
set(THEMES_INC_TEXT "// Generated by CMakeLists.txt from resources/themes/*.css
")
foreach(theme ${BUILTIN_THEMES})
    string(TOLOWER "${theme}" theme_file)
    set(sheet "${CMAKE_CURRENT_SOURCE_DIR}/resources/themes/${theme_file}.css")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${sheet}")
    file(READ "${sheet}" sheet_text)
    string(APPEND THEMES_INC_TEXT "{L\"${theme}\", R\"TINTACSS(${sheet_text})TINTACSS\"},
")
endforeach()
set(THEMES_INC "${THEMES_DIR}/builtin_themes.inc")
set(THEMES_INC_OLD "")
if(EXISTS "${THEMES_INC}")
    file(READ "${THEMES_INC}" THEMES_INC_OLD)
endif()
if(NOT THEMES_INC_OLD STREQUAL THEMES_INC_TEXT)
    file(WRITE "${THEMES_INC}" "${THEMES_INC_TEXT}")
endif()
include_directories("${THEMES_DIR}")

set(CSL_DIR "${CMAKE_CURRENT_BINARY_DIR}/csl")
file(MAKE_DIRECTORY "${CSL_DIR}")
set(CSL_RC "${CSL_DIR}/csl.rc")
set(CSL_RC_TEXT "// Generated by CMakeLists.txt: the packed CSL files\n")
set(CSL_INC_TEXT "// Generated by CMakeLists.txt: name and resource id of each packed CSL file\n")
set(CSL_PACKED "")
set(CSL_ID 400)
foreach(name IN LISTS CSL_BUNDLE)
    if(name MATCHES "^locales-")
        set(source "${CMAKE_CURRENT_SOURCE_DIR}/resources/csl/${name}.xml")
    else()
        set(source "${CMAKE_CURRENT_SOURCE_DIR}/resources/csl/${name}.csl")
    endif()
    set(packed "${CSL_DIR}/${name}.bin")
    add_custom_command(OUTPUT "${packed}"
        COMMAND csl_pack "${source}" "${packed}"
        DEPENDS csl_pack "${source}" VERBATIM)
    list(APPEND CSL_PACKED "${packed}")
    string(APPEND CSL_RC_TEXT "${CSL_ID} RCDATA \"${packed}\"\n")
    string(APPEND CSL_INC_TEXT "{\"${name}\", ${CSL_ID}},\n")
    math(EXPR CSL_ID "${CSL_ID} + 1")
endforeach()
file(WRITE "${CSL_RC}" "${CSL_RC_TEXT}")
file(WRITE "${CSL_DIR}/csl_bundle.inc" "${CSL_INC_TEXT}")
set_source_files_properties("${CSL_RC}" PROPERTIES OBJECT_DEPENDS "${CSL_PACKED}")
add_custom_target(csl_bundle DEPENDS ${CSL_PACKED})
include_directories("${CSL_DIR}")

# Windows resource file (icon)
set(RESOURCES
    resources/tinta.rc
    "${CMAKE_CURRENT_BINARY_DIR}/cmake/regex/licenses.rc"
    ${CSL_RC}
)

# Main executable
add_executable(tinta WIN32 ${SOURCES} ${HEADERS} ${RESOURCES})
add_dependencies(tinta csl_bundle)

target_include_directories(tinta PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${md4c_SOURCE_DIR}/src
)

target_link_libraries(tinta PRIVATE
    md4c tinta_regex
    d2d1
    dwrite
    shell32
    windowscodecs
    urlmon
    ole32
    imm32
    runtimeobject
    d3d11
    dwmapi
    comdlg32
    shlwapi
    winspool
    cabinet
)

if(MSVC)
    # Keep DLLs not needed for the first software frame off the process loader's
    # critical path. They demand-load on first use (dialogs, crashes, Zotero,
    # CSL bundles, IME editing, shell actions, WIC/COM images, GPU warm-up).
    target_link_libraries(tinta PRIVATE delayimp)
    target_link_options(tinta PRIVATE
        /DELAYLOAD:urlmon.dll /DELAYLOAD:winhttp.dll /DELAYLOAD:comdlg32.dll
        /DELAYLOAD:d3d11.dll /DELAYLOAD:d2d1.dll /DELAYLOAD:dwrite.dll
        /DELAYLOAD:dwmapi.dll /DELAYLOAD:dbghelp.dll /DELAYLOAD:ws2_32.dll
        /DELAYLOAD:cabinet.dll /DELAYLOAD:shlwapi.dll /DELAYLOAD:imm32.dll
        /DELAYLOAD:shell32.dll /DELAYLOAD:ole32.dll)
    if(TINTA_LTO)
        target_compile_options(tinta PRIVATE $<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:CXX>>:/GL>)
        string(TOUPPER "${TINTA_PGO}" _tinta_pgo)
        if(_tinta_pgo STREQUAL "GEN")
            target_link_options(tinta PRIVATE $<$<CONFIG:Release>:/LTCG:PGINSTRUMENT>)
        elseif(_tinta_pgo STREQUAL "USE")
            target_link_options(tinta PRIVATE $<$<CONFIG:Release>:/LTCG:PGOPTIMIZE>)
        else()
            target_link_options(tinta PRIVATE $<$<CONFIG:Release>:/LTCG>)
        endif()
    endif()
endif()

target_compile_definitions(tinta PRIVATE UNICODE _UNICODE
    TINTA_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
    TINTA_VERSION_MINOR=${PROJECT_VERSION_MINOR}
    TINTA_VERSION_PATCH=${PROJECT_VERSION_PATCH})

if(BUILD_TESTING)
    add_executable(keymap_tests tests/keymap_tests.cpp src/keymap.cpp)
    target_include_directories(keymap_tests PRIVATE include)
    add_test(NAME keymap COMMAND keymap_tests)

    # Exercise the real input handlers and editor with a message-only test
    # window, including layout-dependent character sequences (#195).
    set(INPUT_TEST_SOURCES ${SOURCES})
    list(REMOVE_ITEM INPUT_TEST_SOURCES src/main_d2d.cpp)
    # The tests that run the whole app share one compiled copy of its
    # sources. Each of them compiled its own before, fifteen copies in all,
    # and that was most of a build. An object library links every file into
    # each test, as listing the files did, and compiles them as those tests
    # did: tinta's definitions, without whole-program optimization. The
    # sources do not read a test's own definitions (its fixtures' paths),
    # which stay with the test's own files.
    add_library(tinta_test_app OBJECT ${INPUT_TEST_SOURCES})
    target_include_directories(tinta_test_app PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_compile_definitions(tinta_test_app PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>)
    target_link_libraries(tinta_test_app PRIVATE $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    add_executable(input_tests tests/input_tests.cpp tests/deleted_tab_tests.cpp tests/file_change_tests.cpp tests/pinned_tab_tests.cpp tests/reopen_closed_tab_tests.cpp tests/scholar_app_tests.cpp tests/paper_export_tests.cpp tests/citation_completion_tests.cpp tests/table_input_tests.cpp tests/docked_preview_tests.cpp tests/table_layout_tests.cpp tests/highlight_layout_tests.cpp tests/window_drag_tests.cpp tests/tab_drop_tests.cpp tests/tab_hover_card_tests.cpp tests/search_panel_tests.cpp tests/superscript_tests.cpp tests/sidepanel_tests.cpp tests/image_tests.cpp tests/search_input_tests.cpp tests/wrapped_cursor_tests.cpp tests/file_fragment_tests.cpp tests/editor_context_tests.cpp tests/editor_features_tests.cpp tests/ui_font_tests.cpp tests/monitor_text_tests.cpp tests/settings_layout_tests.cpp tests/ui_surfaces_tests.cpp tests/find_bar_tests.cpp tests/clipboard_keys_tests.cpp tests/open_mode_tests.cpp tests/reopen_tabs_tests.cpp tests/code_wrap_tests.cpp tests/html_table_tests.cpp tests/print_export_tests.cpp tests/scroll_sync_tests.cpp tests/notification_setting_tests.cpp tests/goto_line_tests.cpp tests/word_delete_tests.cpp tests/autoscroll_tests.cpp tests/tab_find_keys_tests.cpp tests/reading_position_tests.cpp tests/split_scrollbar_tests.cpp tests/touch_tests.cpp tests/editor_drag_tests.cpp tests/byte_order_mark_tests.cpp tests/sheet_tests.cpp tests/live_tests.cpp tests/source_highlight_tests.cpp tests/math_markdown_tests.cpp tests/folding_tests.cpp tests/case_fold_tests.cpp tests/live_parts_tests.cpp tests/preview_unsaved_tests.cpp tests/review_note_tests.cpp tests/link_open_tests.cpp tests/cold_start_tests.cpp tests/first_frame_tests.cpp tests/export_syntax_tests.cpp tests/char_ref_tests.cpp tests/reading_options_tests.cpp tests/text_layout_rest_tests.cpp tests/reader_lines_tests.cpp tests/timestamp_tests.cpp ${CSL_RC})
    add_dependencies(input_tests csl_bundle)
    target_sources(input_tests PRIVATE tests/performance_tests.cpp)
    if(MSVC)
        set_source_files_properties(tests/performance_tests.cpp PROPERTIES
            COMPILE_OPTIONS "$<$<CONFIG:Release>:/O2>")
    endif()
    add_test(NAME performance_regressions COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/performance-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_performance_tests.cmake)
    target_include_directories(input_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(input_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(input_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_DELETED_TAB_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/deleted-tab.md"
        TINTA_FILE_CHANGES_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/file-changes-311.md"
        TINTA_PINNED_TABS_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/pinned-tabs"
        TINTA_REOPEN_TAB_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/reopen-closed-tab"
        TINTA_SCHOLAR_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/scholar"
        TINTA_SHORTCUT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/shortcuts-layouts.md"
        TINTA_TAB_DROP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/tab-drop-position.md"
        TINTA_TAB_HOVER_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/tab-hover-card"
        TINTA_SEARCH_PANEL_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/search-panel"
        TINTA_SUPERSCRIPT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/superscript-subscript.md"
        TINTA_CODE_BASELINE_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/inline-code-baseline-259.md"
        TINTA_PANEL_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/toc-browser-resize.md"
        TINTA_IMAGE_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/image-cache-large.md"
        TINTA_ENCODED_IMAGE_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/encoded-images-293/index.md"
        TINTA_SAME_IMAGE_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/same-image-name"
        TINTA_NETWORK_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/network-paths/index.md"
        TINTA_FIND_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/find-table-focus.md"
        TINTA_WRAP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/wrapped-cursor-selection.md"
        TINTA_SEARCH_WRAP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/search-word-wrap-260.md"
        TINTA_ZOOM_WRAP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/editor-zoom-wrap-266.md"
        TINTA_FRAGMENT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/file-fragments/index.md"
        TINTA_CONTEXT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/editor-context-selection.md"
        TINTA_MULTICURSOR_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/editor-multicursor-251.md"
        TINTA_LIST_MARKS_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/editor-list-marks-304-306.md"
        TINTA_PRINT_EXPORT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/print-word-export-256.md"
        TINTA_PRINT_EXPORT_THEMES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/print-word-export-themes.ini"
        TINTA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME editor_features COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/editor-feature-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_editor_feature_tests.cmake)
    add_test(NAME ui_font_language COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/ui-font-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_ui_font_tests.cmake)
    add_test(NAME monitor_text COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/monitor-text-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/monitor-text-smoothing.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_monitor_text_tests.cmake)
    add_test(NAME settings_layout COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/settings-layout-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/settings-scale.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_settings_layout_tests.cmake)
    add_test(NAME ui_surfaces COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/ui-surfaces-test-$<CONFIG>
        -DTEST_FIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/ui-surfaces
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_ui_surfaces_tests.cmake)
    add_test(NAME clipboard_keys COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/clipboard-keys-test-$<CONFIG>
        -DTEST_FIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_clipboard_keys_tests.cmake)
    add_test(NAME open_mode COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/open-mode-test-$<CONFIG>
        -DTEST_FIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_open_mode_tests.cmake)
    # Reopen tabs from last time (#323): the setting, the launch, the close
    add_test(NAME reopen_tabs COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/reopen-tabs-test-$<CONFIG>
        -DTEST_FIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_reopen_tabs_tests.cmake)
    # Long lines in code blocks (#324): they wrap at the block's edge
    add_test(NAME code_wrap COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/code-wrap-test-$<CONFIG>
        -DTEST_FIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_code_wrap_tests.cmake)
    # Tables written in HTML (#325): rows and cells, joined cells, the page around them
    add_test(NAME html_tables COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/html-table-test-$<CONFIG>
        -DTEST_FIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_html_table_tests.cmake)
    add_test(NAME find_bar COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/find-bar-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/find-bar-319.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_find_bar_tests.cmake)
    add_test(NAME print_and_word_export COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/print-export-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_print_export_tests.cmake)
    add_test(NAME editor_context_selection COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/editor-context-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_editor_context_tests.cmake)
    add_test(NAME file_fragment_navigation COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/file-fragment-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_file_fragment_tests.cmake)
    add_test(NAME wrapped_cursor_navigation COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/wrapped-cursor-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_wrapped_cursor_tests.cmake)
    add_test(NAME edit_preview_scroll_sync COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/scroll-sync-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/scroll-sync-267/docs/scroll-sync.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_scroll_sync_tests.cmake)
    add_test(NAME search_input_focus COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/search-input-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_search_input_tests.cmake)
    add_test(NAME image_cache_and_decode COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/image-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_image_tests.cmake)
    add_test(NAME input_shortcuts COMMAND input_tests)
    add_test(NAME table_and_modifier_input COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/table-input-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_table_input_tests.cmake)
    add_test(NAME docked_preview_and_hints COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/docked-preview-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_docked_preview_tests.cmake)
    add_test(NAME wide_table_layout COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/table-layout-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_table_layout_tests.cmake)
    add_test(NAME highlight_layout COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/highlight-layout-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_highlight_layout_tests.cmake)
    # Equations in a document (#314): numbers, two in a row, references
    add_test(NAME math_markdown COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/math-markdown-test-$<CONFIG>
        -DTEST_FIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/math-tags-314.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_math_markdown_tests.cmake)
    # Folding sections in the reading view (#316)
    add_test(NAME folding_sections COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/folding-test-$<CONFIG>
        -DTEST_FIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/folding-sections-316.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_folding_tests.cmake)
    # Text found in any case, beyond A to Z
    add_test(NAME find_any_case COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/case-fold-test-$<CONFIG>
        -DTEST_FIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/find-any-case
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_case_fold_tests.cmake)
    # A block of thousands of lines in Live: laid out in parts, a key its part
    add_test(NAME live_large_block COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/live-parts-test-$<CONFIG>
        -DTEST_FIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/live-large-block.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_live_parts_tests.cmake)
    # Unsaved edits under the print preview: asked about, not lost
    add_test(NAME print_preview_unsaved COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/preview-unsaved-test-$<CONFIG>
        -DTEST_FIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/print-preview-unsaved.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_preview_unsaved_tests.cmake)
    # A review note deleted or changed after the text changed: its own comment only
    add_test(NAME review_notes_after_edit COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/review-notes-test-$<CONFIG>
        -DTEST_FIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/review-notes-edited.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_review_note_tests.cmake)
    # What a click on a link hands to the shell, and what it asks about first
    add_test(NAME link_opening COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/link-opening-test-$<CONFIG>
        -DTEST_FIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/link-opening.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_link_open_tests.cmake)
    add_test(NAME window_drag_and_title_space COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/window-drag-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_window_drag_tests.cmake)
    add_test(NAME contents_and_panel_resize COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/sidepanel-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_sidepanel_tests.cmake)
    add_test(NAME superscript_and_learn COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/superscript-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_superscript_tests.cmake)
    add_test(NAME tab_drop_position COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/tab-drop-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_tab_drop_tests.cmake)
    add_test(NAME deleted_tab COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/deleted-tab-memory-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_deleted_tab_tests.cmake)
    # A file changed by another program while the reader or an editor shows it (#311)
    add_test(NAME file_changes COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/file-change-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_file_change_tests.cmake)
    # Pinned tabs and the remembered window pin (#312)
    add_test(NAME pinned_tabs COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/pinned-tab-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_pinned_tab_tests.cmake)
    # Reopen closed tab: Ctrl+Shift+T and the tab menu's recent rows
    add_test(NAME reopen_closed_tab COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/reopen-closed-tab-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_reopen_closed_tab_tests.cmake)
    # Scholar in the window: citations, references, the card and the click
    add_test(NAME scholar_in_app COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/scholar-app-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_scholar_app_tests.cmake)
    # Paper export: title block, two columns, page numbers, running heads, Word
    add_test(NAME paper_export COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/paper-export-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_paper_export_tests.cmake)
    # Citation completion in Live and Source, and the Cite button's Zotero
    add_test(NAME citation_completion COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/citation-completion-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_citation_completion_tests.cmake)
    add_test(NAME notification_setting COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/notification-setting-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_notification_setting_tests.cmake)
    add_test(NAME goto_line COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/goto-line-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/goto-line-276.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_goto_line_tests.cmake)
    # Ctrl+Backspace and Ctrl+Delete take a word in the source (#330)
    add_test(NAME word_delete COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/word-delete-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/word-delete-330.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_word_delete_tests.cmake)
    add_test(NAME middle_click_scroll COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/autoscroll-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/middle-click-scroll-331.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_autoscroll_tests.cmake)
    add_test(NAME cold_start COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/cold-start-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/cold-start-344
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_cold_start_tests.cmake)
    add_test(NAME first_frame COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/first-frame-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/first-frame-345
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_first_frame_tests.cmake)
    add_test(NAME export_syntax COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/export-syntax-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/export-syntax-341.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_export_syntax_tests.cmake)
    add_test(NAME char_refs COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/char-ref-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/html-entities-352.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_char_ref_tests.cmake)
    add_test(NAME reading_options COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/reading-options-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/reading-options.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_reading_options_tests.cmake)
    add_test(NAME reader_lines COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/reader-lines-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/source-lines-374.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_reader_lines_tests.cmake)
    add_test(NAME timestamp COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/timestamp-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/timestamp-378.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_timestamp_tests.cmake)
    add_test(NAME text_layout_rest COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/text-layout-rest-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_text_layout_rest_tests.cmake)
    add_test(NAME tab_find_keys COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/tab-find-keys-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/tab-find-keys
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_tab_find_keys_tests.cmake)
    add_test(NAME reading_position COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/reading-position-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/reading-position-279.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_reading_position_tests.cmake)
    add_test(NAME split_scrollbars COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/split-scrollbar-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/split-scrollbars-280.md
        -DTEST_DOC2=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/editor-scrollbar-291.md
        -DTEST_DOC3=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/editor-long-lines-314.md
        -DTEST_DOC4=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/scrollbar-over-table-372.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_split_scrollbar_tests.cmake)
    add_test(NAME editor_drag_move COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/editor-drag-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/editor-drag-move-289.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_editor_drag_tests.cmake)
    add_test(NAME touch_gestures COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/touch-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/touch-gestures-286.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_touch_tests.cmake)
    add_test(NAME tab_hover_card COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/tab-hover-card-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_tab_hover_card_tests.cmake)
    add_test(NAME search_results_panel COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/search-panel-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_search_panel_tests.cmake)
    add_test(NAME byte_order_mark COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/byte-order-mark-test-$<CONFIG>
        -DTEST_DOC=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/byte-order-mark.md
        -DTEST_DOC2=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/byte-order-mark-frontmatter.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_byte_order_mark_tests.cmake)

    add_executable(file_path_tests tests/file_path_tests.cpp)
    target_include_directories(file_path_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(file_path_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(file_path_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>)
    add_test(NAME copy_file_path COMMAND file_path_tests)

    add_executable(list_layout_tests tests/list_layout_tests.cpp)
    target_include_directories(list_layout_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(list_layout_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(list_layout_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_LIST_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/list-block-order.md")
    add_test(NAME list_block_order COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:list_layout_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/list-layout-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_portable_test.cmake)

    add_executable(nesting_tests tests/nesting_tests.cpp)
    target_include_directories(nesting_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(nesting_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(nesting_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_DEEP_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/deep-nesting.md")
    add_test(NAME deep_nesting COMMAND nesting_tests)

    add_executable(code_block_layout_tests tests/code_block_layout_tests.cpp)
    target_include_directories(code_block_layout_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(code_block_layout_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(code_block_layout_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_CODE_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/code-block-spacing.md"
        TINTA_COPY_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/code-block-copy-269.md"
        TINTA_MERMAID_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mermaid-front-matter-261.md"
        TINTA_MERMAID_LABELS_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mermaid-multiline-labels-281.md"
        TINTA_MERMAID_C4_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mermaid-c4-labels.md"
        TINTA_MERMAID_ASYMMETRIC_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mermaid-asymmetric-shape.md"
        TINTA_MERMAID_STATES_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mermaid-state-diagrams.md")
    add_test(NAME code_block_layout COMMAND code_block_layout_tests)

    add_executable(syntax_tests tests/syntax_tests.cpp)
    target_include_directories(syntax_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(syntax_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(syntax_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_SYNTAX_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    add_test(NAME syntax_highlighting COMMAND syntax_tests)

    add_executable(frontmatter_tests tests/frontmatter_tests.cpp)
    target_include_directories(frontmatter_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(frontmatter_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(frontmatter_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_FRONTMATTER_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    add_test(NAME frontmatter COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:frontmatter_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/frontmatter-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_portable_test.cmake)

    add_executable(footnote_tests tests/footnote_tests.cpp)
    target_include_directories(footnote_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(footnote_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(footnote_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_FOOTNOTE_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/footnotes.md")
    add_test(NAME footnotes COMMAND footnote_tests)

    add_executable(script_span_tests tests/script_span_tests.cpp)
    target_include_directories(script_span_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(script_span_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(script_span_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_TILDE_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/tilde-ranges-277.md")
    add_test(NAME tilde_ranges COMMAND script_span_tests)

    add_executable(html_span_tests tests/html_span_tests.cpp)
    target_include_directories(html_span_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(html_span_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(html_span_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_HTML_SPAN_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/html-inline-tags-263.md"
        TINTA_MARKED_EMPHASIS_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/struck-and-marked-emphasis.md")
    add_test(NAME html_spans COMMAND html_span_tests)

    add_executable(rich_copy_tests tests/rich_copy_tests.cpp)
    target_include_directories(rich_copy_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(rich_copy_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(rich_copy_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_RICH_COPY_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/rich-copy-bold.md")
    add_test(NAME rich_copy COMMAND rich_copy_tests)

    add_executable(blockquote_layout_tests tests/blockquote_layout_tests.cpp)
    target_include_directories(blockquote_layout_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(blockquote_layout_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(blockquote_layout_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_QUOTE_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/blockquote-spacing.md"
        TINTA_HTML_QUOTE_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/html-blockquote-text.md")
    add_test(NAME blockquote_layout COMMAND blockquote_layout_tests)

    add_executable(theme_tests tests/theme_tests.cpp tests/theme_colour_tests.cpp tests/theme_css_tests.cpp
        tests/page_style_tests.cpp tests/theme_chrome_tests.cpp tests/font_names_tests.cpp)
    target_include_directories(theme_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(theme_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(theme_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_THEME_CSS_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/theme-css"
        TINTA_THEME_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/inline-code-color.md"
        TINTA_THEME_FONTS_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/theme-editor-fonts-265.md"
        TINTA_INLINE_BG_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/inline-code-background-278.md"
        TINTA_MISSING_FONT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/missing-font-symbols-264.md")
    add_test(NAME inline_code_theme COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:theme_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/theme-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_portable_test.cmake)

    add_executable(context_menu_tests tests/context_menu_tests.cpp src/context_menu.cpp
        src/markdown.cpp src/footnotes.cpp ${THEME_SOURCES} src/config_dir.cpp
        src/plantuml.cpp src/plantuml_queue.cpp)
    target_include_directories(context_menu_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(context_menu_tests PRIVATE md4c tinta_regex shell32 dwrite)
    target_compile_definitions(context_menu_tests PRIVATE UNICODE _UNICODE)
    add_test(NAME context_menu COMMAND context_menu_tests)

    add_executable(math_parser_tests tests/math_parser_tests.cpp src/math_parser.cpp src/math_macros.cpp)
    target_include_directories(math_parser_tests PRIVATE src)
    add_test(NAME math_parser COMMAND math_parser_tests)

    add_executable(math_layout_tests tests/math_layout_tests.cpp
        src/math_parser.cpp src/math_macros.cpp src/math_render.cpp src/markdown.cpp src/footnotes.cpp ${THEME_SOURCES} src/config_dir.cpp
        src/plantuml.cpp src/plantuml_queue.cpp)
    target_include_directories(math_layout_tests PRIVATE include src ${md4c_SOURCE_DIR}/src)
    target_link_libraries(math_layout_tests PRIVATE md4c tinta_regex d2d1 dwrite windowscodecs shell32 ole32)
    target_compile_definitions(math_layout_tests PRIVATE UNICODE _UNICODE
        TINTA_MATH_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/math-compatibility.md")
    add_test(NAME math_layout COMMAND math_layout_tests)

    add_executable(mermaid_tests
        tests/mermaid_tests.cpp
        src/mermaid.cpp
        src/mermaid_ext.cpp
        src/mermaid_seq.cpp
        src/mermaid_pie.cpp
        src/mermaid_uml.cpp
        src/mermaid_git.cpp
        src/mermaid_gantt.cpp
        src/mermaid_charts.cpp
        src/mermaid_narrative.cpp
        src/mermaid_grid.cpp
        src/mermaid_charts2.cpp
        src/mermaid_block.cpp
        src/mermaid_c4.cpp
    )
    target_include_directories(mermaid_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_compile_definitions(mermaid_tests PRIVATE
        TINTA_MERMAID_FRONT_MATTER_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mermaid-front-matter-261.md"
        TINTA_MERMAID_C4_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mermaid-c4-labels.md"
        TINTA_MERMAID_ASYMMETRIC_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mermaid-asymmetric-shape.md"
        TINTA_MERMAID_SUBGRAPH_DIRECTION_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mermaid-subgraph-direction-326.md")
    add_test(NAME mermaid_parser COMMAND mermaid_tests)

    # Sheets: the JSON Canvas model, the .smd format and the layouts
    add_executable(sheet_model_tests
        tests/sheet_model_tests.cpp
        src/sheet_model.cpp
        src/json.cpp
        src/frontmatter.cpp
        src/mermaid.cpp
        src/mermaid_ext.cpp
        src/mermaid_seq.cpp
        src/mermaid_pie.cpp
        src/mermaid_uml.cpp
        src/mermaid_git.cpp
        src/mermaid_gantt.cpp
        src/mermaid_charts.cpp
        src/mermaid_narrative.cpp
        src/mermaid_grid.cpp
        src/mermaid_charts2.cpp
        src/mermaid_block.cpp
        src/mermaid_c4.cpp
    )
    target_include_directories(sheet_model_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_compile_definitions(sheet_model_tests PRIVATE
        TINTA_SHEET_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/sheets")
    add_test(NAME sheet_model COMMAND sheet_model_tests)
    # Sheets in the window: the fixture sheet worked through the handlers
    add_test(NAME sheet_canvas COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/sheet-test-$<CONFIG>
        -DTEST_FIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/sheets
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_sheet_tests.cmake)
    # Live: a document typed in where it reads, through the handlers
    add_test(NAME live_editor COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/live-test-$<CONFIG>
        -DTEST_FIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/live
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_live_tests.cmake)
    # Markdown in the source editor in colour (#268): the fixture's drawn lines
    add_test(NAME source_highlight COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:input_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/source-highlight-test-$<CONFIG>
        -DTEST_FIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/editor-highlighting-268.md
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_source_highlight_tests.cmake)

    # PlantUML CLI test double (used by the plantuml suites; no Java needed).
    add_executable(fake_plantuml tests/fake_plantuml.cpp)

    # PlantUML core module unit suite: language gate, tool model, preamble
    # injection, cache key, command line and sync render, all driven against
    # the fake CLI double (no Java needed), plus the tool-discovery
    # precedence and the plantumlPath settings round-trip. Both tests run
    # through a portable driver: the suite exercises saveSettings/loadSettings
    # on a temp settings.ini and must never touch %APPDATA%\Tinta.
    add_executable(plantuml_tests tests/plantuml_tests.cpp src/plantuml.cpp
        src/settings.cpp src/i18n.cpp src/config_dir.cpp
        src/frontmatter.cpp src/keymap.cpp
        src/plantuml_queue.cpp)
    target_include_directories(plantuml_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(plantuml_tests PRIVATE shell32)
    target_compile_definitions(plantuml_tests PRIVATE UNICODE _UNICODE
        TINTA_FAKE_PLANTUML="$<TARGET_FILE:fake_plantuml>"
        TINTA_PLANTUML_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/src/plantuml.cpp")
    add_dependencies(plantuml_tests fake_plantuml)
    add_test(NAME plantuml_parser COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:plantuml_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/plantuml-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_plantuml_tests.cmake)
    add_test(NAME plantuml_parser_selfcheck COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:plantuml_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/plantuml-selfcheck-test-$<CONFIG>
        -DTEST_ARGS=--expect-failure
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_plantuml_tests.cmake)
    set_tests_properties(plantuml_parser_selfcheck PROPERTIES WILL_FAIL TRUE)

    # PlantUML inside the app: layout, print preview, Word export, settings
    add_executable(plantuml_app_tests tests/plantuml_app_tests.cpp)
    target_include_directories(plantuml_app_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(plantuml_app_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(plantuml_app_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_FAKE_PLANTUML="$<TARGET_FILE:fake_plantuml>"
        TINTA_TRANSPARENT_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/plantuml-transparent")
    add_dependencies(plantuml_app_tests fake_plantuml)
    add_test(NAME plantuml_in_app COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:plantuml_app_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/plantuml-app-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_portable_test.cmake)

    add_executable(document_tests
        tests/document_tests.cpp
        src/document.cpp src/frontmatter.cpp ${SCHOLAR_SOURCES}
        src/markdown.cpp src/footnotes.cpp
    )
    target_include_directories(document_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${md4c_SOURCE_DIR}/src
    )
    target_link_libraries(document_tests PRIVATE md4c tinta_regex cabinet)
    target_compile_definitions(document_tests PRIVATE
        TINTA_BOM_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/byte-order-mark.md"
        TINTA_BOM_FRONTMATTER_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/byte-order-mark-frontmatter.md"
        TINTA_MARKED_EMPHASIS_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/struck-and-marked-emphasis.md")
    add_test(NAME document_types COMMAND document_tests)

    # Scholar (docs/specs/scholar.md): figures, tables, equations, citations
    add_executable(scholar_tests
        tests/scholar_tests.cpp
        src/document.cpp src/frontmatter.cpp ${SCHOLAR_SOURCES}
        src/markdown.cpp src/footnotes.cpp
        ${CSL_RC}
    )
    add_dependencies(scholar_tests csl_bundle)
    target_include_directories(scholar_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${md4c_SOURCE_DIR}/src
    )
    target_link_libraries(scholar_tests PRIVATE md4c tinta_regex cabinet)
    target_compile_definitions(scholar_tests PRIVATE UNICODE _UNICODE
        TINTA_SCHOLAR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/scholar")
    add_test(NAME scholar COMMAND scholar_tests)

    # Word and character counting (#240): plain text and parsed Markdown
    add_executable(wordcount_tests
        tests/wordcount_tests.cpp
        src/wordcount.cpp
        src/document.cpp src/frontmatter.cpp ${SCHOLAR_SOURCES}
        src/markdown.cpp src/footnotes.cpp
    )
    target_include_directories(wordcount_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${md4c_SOURCE_DIR}/src
    )
    target_link_libraries(wordcount_tests PRIVATE md4c tinta_regex cabinet)
    target_compile_definitions(wordcount_tests PRIVATE UNICODE _UNICODE
        TINTA_COUNT_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/word-count-240.md")
    add_test(NAME word_count COMMAND wordcount_tests)

    add_executable(inline_style_tests
        tests/inline_style_tests.cpp
        src/inline_style.cpp
        src/markdown.cpp src/footnotes.cpp
        ${THEME_SOURCES}
        src/config_dir.cpp
        src/plantuml.cpp src/plantuml_queue.cpp
    )
    target_include_directories(inline_style_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${md4c_SOURCE_DIR}/src
    )
    target_link_libraries(inline_style_tests PRIVATE md4c tinta_regex d2d1 dwrite windowscodecs shell32)
    target_compile_definitions(inline_style_tests PRIVATE UNICODE _UNICODE)
    add_test(NAME inline_styles COMMAND inline_style_tests)

    add_executable(i18n_tests
        tests/i18n_tests.cpp
        src/i18n.cpp
        src/config_dir.cpp
    )
    target_include_directories(i18n_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_link_libraries(i18n_tests PRIVATE shell32)
    target_compile_definitions(i18n_tests PRIVATE UNICODE _UNICODE
        TINTA_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
    add_test(NAME i18n COMMAND i18n_tests)

    add_executable(russian_ui_tests tests/russian_ui_tests.cpp)
    target_include_directories(russian_ui_tests PRIVATE include ${md4c_SOURCE_DIR}/src)
    target_link_libraries(russian_ui_tests PRIVATE tinta_test_app $<TARGET_PROPERTY:tinta,LINK_LIBRARIES>)
    target_compile_definitions(russian_ui_tests PRIVATE $<TARGET_PROPERTY:tinta,COMPILE_DEFINITIONS>
        TINTA_RUSSIAN_UI_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/russian-interface.md")
    add_test(NAME russian_interface COMMAND ${CMAKE_COMMAND}
        -DTEST_BINARY=$<TARGET_FILE:russian_ui_tests>
        -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/russian-ui-test-$<CONFIG>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_russian_ui_tests.cmake)

    add_executable(config_path_tests
        tests/config_path_tests.cpp
        src/config_dir.cpp
    )
    target_include_directories(config_path_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_link_libraries(config_path_tests PRIVATE shell32)
    target_compile_definitions(config_path_tests PRIVATE UNICODE _UNICODE)
    add_test(NAME config_paths COMMAND config_path_tests)

    # Scholar: BibTeX, BibLaTeX, CSL-JSON and CSL YAML read into references
    add_executable(bib_tests tests/bib_tests.cpp src/bib.cpp src/json.cpp src/yaml.cpp)
    target_include_directories(bib_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_compile_definitions(bib_tests PRIVATE
        TINTA_SCHOLAR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/scholar")
    add_test(NAME bibliography COMMAND bib_tests)

    # The YAML reader front matter and CSL YAML are read with
    add_executable(yaml_tests tests/yaml_tests.cpp src/yaml.cpp src/json.cpp)
    target_include_directories(yaml_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME yaml COMMAND yaml_tests)

    # Scholar: pandoc's citation syntax, against the fixture library's keys
    add_executable(cite_tests tests/cite_tests.cpp src/cite.cpp src/bib.cpp src/json.cpp src/yaml.cpp)
    target_include_directories(cite_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_compile_definitions(cite_tests PRIVATE
        TINTA_SCHOLAR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/scholar")
    add_test(NAME citation_syntax COMMAND cite_tests)

    # CSS themes: the engine on its own (docs/specs/theming.md)
    add_executable(css_tests tests/css_tests.cpp src/css.cpp src/css_values.cpp src/css_props.cpp
        src/css_parse.cpp src/css_cascade.cpp)
    target_include_directories(css_tests PRIVATE include)
    target_compile_definitions(css_tests PRIVATE
        TINTA_CSS_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/theme-css")
    add_test(NAME css_engine COMMAND css_tests)

    # Typora and Obsidian themes imported as CSS themes, read back by the engine
    add_executable(css_import_tests tests/css_import_tests.cpp src/css_import.cpp src/css.cpp src/css_values.cpp
        src/css_props.cpp src/css_parse.cpp src/css_cascade.cpp)
    target_include_directories(css_import_tests PRIVATE include)
    target_compile_definitions(css_import_tests PRIVATE
        TINTA_CSS_IMPORT_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/theme-css/import")
    add_test(NAME css_import COMMAND css_import_tests)

    # Scholar's CSL processor and XML reader against the bundled styles
    # (docs/specs/scholar.md); a console program, no window
    add_executable(csl_tests tests/csl_tests.cpp
        src/xml.cpp src/bib.cpp src/json.cpp src/yaml.cpp src/csl_text.cpp src/csl_style.cpp src/csl_render.cpp src/csl_process.cpp)
    target_include_directories(csl_tests PRIVATE include src)
    target_compile_definitions(csl_tests PRIVATE TINTA_CSL_DIR="${CMAKE_CURRENT_SOURCE_DIR}/resources/csl")
    add_test(NAME csl_processor COMMAND csl_tests)
endif()

# Install
install(TARGETS tinta RUNTIME DESTINATION bin)
