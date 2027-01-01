cmake_minimum_required(VERSION 3.20)
project(stc VERSION 0.9.16 LANGUAGES C CXX)
set(STC_STAGE "-alpha")  # Follows the number in --version; empty for a stable release.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(desktop INTERFACE)
if(STC_HEADERS)
  # Local development headers, with the host Ubuntu desktop runtime.
  set(inc "${STC_HEADERS}/usr/include")
  target_include_directories(desktop SYSTEM INTERFACE
    ${inc} ${inc}/gtk-3.0 ${inc}/glib-2.0 ${inc}/pango-1.0 ${inc}/cairo
    ${inc}/atk-1.0 ${inc}/gdk-pixbuf-2.0 ${inc}/harfbuzz ${inc}/freetype2
    ${STC_HEADERS}/usr/lib/${CMAKE_LIBRARY_ARCHITECTURE}/glib-2.0/include)
  target_link_libraries(desktop INTERFACE
    -l:libgtk-3.so.0 -l:libgdk-3.so.0 -l:libpangocairo-1.0.so.0
    -l:libpango-1.0.so.0 -l:libcairo.so.2 -l:libcairo-gobject.so.2 -l:libatk-1.0.so.0
    -l:libgdk_pixbuf-2.0.so.0 -l:libgio-2.0.so.0 -l:libgobject-2.0.so.0
    -l:libglib-2.0.so.0 -l:libgmodule-2.0.so.0 -l:libfontconfig.so.1 -l:libpcre2-8.so.0)
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0 gmodule-no-export-2.0 fontconfig libpcre2-8)
  target_link_libraries(desktop INTERFACE PkgConfig::GTK3)
endif()

set(sci ${PROJECT_SOURCE_DIR}/.local/src/scintilla)
set(lex ${PROJECT_SOURCE_DIR}/.local/src/lexilla)
file(GLOB editor_sources ${sci}/src/*.cxx ${sci}/gtk/*.cxx)
file(GLOB lexer_sources ${lex}/lexlib/*.cxx)
# Lexilla 5.6.0's char overload calls itself for ASCII bibliography fields.
# Qualify the library helper in a generated copy, keeping upstream untouched.
file(READ "${lex}/lexers/LexBibTeX.cxx" bib)
string(REPLACE "IsASCII(ch) && IsAlphaNumeric(ch)" "IsASCII(ch) && Lexilla::IsAlphaNumeric(ch)" bib "${bib}")
file(CONFIGURE OUTPUT LexBibTeX.cxx CONTENT "${bib}" @ONLY)
add_library(engine STATIC ${editor_sources} ${sci}/gtk/scintilla-marshal.c
  ${lexer_sources} ${lex}/lexers/LexPython.cxx ${lex}/lexers/LexLaTeX.cxx ${lex}/lexers/LexProps.cxx
  ${lex}/lexers/LexJSON.cxx ${lex}/lexers/LexCSS.cxx ${lex}/lexers/LexCPP.cxx ${lex}/lexers/LexHTML.cxx
  ${CMAKE_CURRENT_BINARY_DIR}/LexBibTeX.cxx)
target_include_directories(engine PUBLIC ${sci}/include ${lex}/include ${lex}/lexlib PRIVATE ${sci}/src)
# STC has its own regular expressions, in src/project/pattern.cpp. std::regex can end the program in a long line.
target_compile_definitions(engine PUBLIC GTK PRIVATE NO_CXX11_REGEX)
target_link_libraries(engine PUBLIC desktop)
# Only the half of libyaml that reads.
set(yaml ${PROJECT_SOURCE_DIR}/.local/src/libyaml)
add_library(yaml STATIC ${yaml}/src/api.c ${yaml}/src/reader.c ${yaml}/src/scanner.c ${yaml}/src/parser.c)
target_include_directories(yaml SYSTEM PUBLIC ${yaml}/include)
target_compile_definitions(yaml PUBLIC YAML_DECLARE_STATIC PRIVATE YAML_VERSION_MAJOR=0 YAML_VERSION_MINOR=2 YAML_VERSION_PATCH=5 YAML_VERSION_STRING="0.2.5")
target_compile_options(yaml PRIVATE -w)
# The themes are part of the program, which writes them to the settings folder.
# The first two complete the files that leave colours out.
set(themes "Mariana" "Solarized Light" "Solarized Dark" "Catppuccin Mocha" "Catppuccin Macchiato" "Catppuccin Frappe" "Catppuccin Latte"
  "Dracula" "Gruvbox Dark" "Gruvbox Light" "Monokai" "Nord" "One Dark" "One Light" "Tokyo Night" "Tokyo Night Light")
list(TRANSFORM themes PREPEND "${PROJECT_SOURCE_DIR}/data/themes/" OUTPUT_VARIABLE theme_files)
list(TRANSFORM theme_files APPEND ".ini")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${theme_files})
foreach(name IN LISTS themes)
  file(READ "${PROJECT_SOURCE_DIR}/data/themes/${name}.ini" text)
  string(APPEND theme_texts "    {\"${name}\", R\"theme(${text})theme\"},\n")
endforeach()
configure_file(src/themes.cpp.in themes.cpp @ONLY)
add_executable(stc src/main.cpp src/theme.cpp ${CMAKE_CURRENT_BINARY_DIR}/themes.cpp src/app/process.cpp src/app/lifecycle.cpp
  src/app/window.cpp src/app/files.cpp src/app/session.cpp src/app/commands.cpp
  src/app/find.cpp src/app/palette.cpp src/app/settings.cpp src/app/keymap.cpp src/app/preferences.cpp src/app/projects.cpp src/app/places.cpp src/app/assist.cpp
  src/app/project.cpp src/app/sidebar.cpp src/app/changes.cpp src/app/brackets.cpp src/app/csv.cpp src/app/lint.cpp src/app/search_panel.cpp src/app/replacepreview.cpp src/app/python.cpp src/app/servers.cpp src/app/copilot.cpp src/app/repl.cpp src/app/replkeep.cpp src/app/latex.cpp
  src/app/layout.cpp src/app/tabdrag.cpp src/app/hover.cpp src/app/minimap.cpp src/app/scrollmarks.cpp src/app/menu.cpp src/app/themes.cpp src/app/spelling.cpp src/app/hardwrap.cpp src/app/branch.cpp src/app/marks.cpp src/app/openfiles.cpp src/app/toolconfig.cpp src/app/count.cpp src/app/terminal.cpp src/app/suggest.cpp src/app/termselect.cpp src/app/searched.cpp src/app/messages.cpp
  src/app/folding.cpp src/app/beside.cpp src/app/bookmarks.cpp src/app/inselection.cpp src/app/selecting.cpp src/app/symbols.cpp src/app/cells.cpp src/app/hunks.cpp src/app/localhistory.cpp
  src/app/citation.cpp src/app/preview.cpp src/app/blame.cpp
  src/editor/editor.cpp src/editor/highlight.cpp src/editor/markdown.cpp src/editor/markup.cpp src/editor/rst.cpp src/editor/yaml.cpp src/io/disk.cpp src/io/encoding.cpp src/io/journal.cpp src/io/worker.cpp
  src/project/ignore.cpp src/project/index.cpp src/project/fuzzy.cpp src/project/search.cpp src/project/pattern.cpp
  src/project/projectfile.cpp src/project/icons.cpp src/project/linediff.cpp src/project/hunks.cpp src/project/scan.cpp src/project/git.cpp
  src/tools/json.cpp src/tools/lint.cpp src/tools/csv.cpp src/tools/spawn.cpp src/tools/repl_text.cpp src/tools/pydef.cpp src/tools/pipe.cpp src/tools/lsp.cpp src/tools/tex.cpp src/tools/prose.cpp src/tools/hardwrap.cpp src/tools/spell.cpp src/tools/remember.cpp
  src/tools/blocks.cpp src/tools/symbols.cpp src/tools/pycell.cpp src/tools/cite.cpp src/tools/ghost.cpp src/tools/texpreview.cpp src/io/history.cpp src/io/packed.cpp)
target_include_directories(stc PRIVATE src)
target_compile_definitions(stc PRIVATE STC_VERSION="${PROJECT_VERSION}${STC_STAGE}")
target_compile_options(stc PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(stc PRIVATE engine yaml)
# Counting words is ten times as fast when the compiler works on many bytes at once.
set_source_files_properties(src/app/count.cpp PROPERTIES COMPILE_OPTIONS -O3)

# Unit checks for the journal, saves, ignore rules, ranking, index and search.
add_executable(stc-unit tests/unit.cpp tests/selections.cpp tests/counting.cpp src/theme.cpp ${CMAKE_CURRENT_BINARY_DIR}/themes.cpp src/app/settings.cpp src/app/keymap.cpp src/editor/highlight.cpp src/editor/markdown.cpp src/editor/markup.cpp src/editor/rst.cpp src/editor/yaml.cpp src/io/disk.cpp src/io/encoding.cpp src/io/journal.cpp src/io/worker.cpp
  src/project/ignore.cpp src/project/index.cpp src/project/fuzzy.cpp src/project/search.cpp src/project/pattern.cpp
  src/project/projectfile.cpp src/project/icons.cpp src/project/linediff.cpp src/project/hunks.cpp src/project/scan.cpp src/project/git.cpp
  src/tools/json.cpp src/tools/lint.cpp src/tools/csv.cpp src/tools/spawn.cpp src/tools/repl_text.cpp src/tools/pydef.cpp src/tools/pipe.cpp src/tools/lsp.cpp src/tools/tex.cpp src/tools/prose.cpp src/tools/hardwrap.cpp src/tools/spell.cpp src/tools/remember.cpp
  src/tools/blocks.cpp src/tools/symbols.cpp src/tools/pycell.cpp src/tools/cite.cpp src/tools/ghost.cpp src/tools/texpreview.cpp src/io/history.cpp src/io/packed.cpp)
target_include_directories(stc-unit PRIVATE src)
set_source_files_properties(tests/selections.cpp tests/counting.cpp PROPERTIES INCLUDE_DIRECTORIES ${sci}/src)
target_compile_definitions(stc-unit PRIVATE STC_SOURCE_DIR="${PROJECT_SOURCE_DIR}" STC_VERSION="${PROJECT_VERSION}${STC_STAGE}")
target_compile_options(stc-unit PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(stc-unit PRIVATE engine yaml)

# STC itself, with random sequences of what a person and other programs do. Only for tests/sequences.py.
add_executable(stc-sequences EXCLUDE_FROM_ALL tests/sequences.cpp $<TARGET_OBJECTS:stc>)
target_include_directories(stc-sequences PRIVATE src)
target_compile_options(stc-sequences PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(stc-sequences PRIVATE engine yaml)
