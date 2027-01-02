cmake_minimum_required(VERSION 3.19)  # cmake_language(DEFER)
project(crosspoint_reader_tests C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Release means -O3, which this suite cannot use: it runs in under 20 s, and -O3 costs a clean build a quarter of its
# time. The firmware builds at -Os, so -O3 is no closer to the device. Timing work on the host tools wants it all the
# same: configure with -DHOST_TEST_OPT=-O3.
set(HOST_TEST_OPT "-O1" CACHE STRING "Optimization level of a Release host test build")
string(REPLACE "-O3" "${HOST_TEST_OPT}" CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}")
string(REPLACE "-O3" "${HOST_TEST_OPT}" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")

# A compile cache, when the machine has one. CI keeps its cache between runs; on a desk, a branch switch stops costing a
# rebuild of everything it touched.
find_program(CCACHE_PROGRAM ccache)
if(CCACHE_PROGRAM)
  set(CMAKE_C_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
  set(CMAKE_CXX_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
endif()

# On 32-bit x86 hosts (e.g. MinGW i686) GCC defaults to -mfpmath=387. The x87 FPU
# evaluates float expressions at 80-bit extended precision and rounds only on
# store, so a result that is exactly 460.0 under SSE can be 459.99999... here --
# and layout truncates rather than rounds, e.g. (int)(dims.width * scale) in
# ChapterHtmlSlimParser. That turns into off-by-one image dimensions and word
# positions, which makes the golden dumps fail locally while CI (x86-64, SSE2)
# passes. Pin the host tests to SSE2 so they reproduce CI bit-for-bit.
# Firmware targets RISC-V and is unaffected either way.
if(CMAKE_SIZEOF_VOID_P EQUAL 4 AND CMAKE_SYSTEM_PROCESSOR MATCHES "(i.86|x86|AMD64)")
  add_compile_options(-msse2 -mfpmath=sse)
endif()

include(FetchContent)

FetchContent_Declare(
  googletest
  GIT_REPOSITORY https://github.com/google/googletest.git
  GIT_TAG v1.17.0
)

set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

set(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

# What EpdFont.cpp needs to tell a mark that overlays its letter (lib/EpdFont/MarkOverlay.h): minibidi and BidiUtils.
# Every target that compiles EpdFont.cpp lists these.
set(BIDI_MARK_SOURCES
  ${REPO_ROOT}/lib/MiniBidi/minibidi.c
  ${REPO_ROOT}/lib/MiniBidi/BidiUtils.cpp
)
set(BIDI_MARK_INCLUDES
  ${REPO_ROOT}/lib/MiniBidi
  ${REPO_ROOT}/lib/Memory
)

file(GLOB OT_SHAPER_SOURCES ${REPO_ROOT}/lib/OtShaper/*.cpp)
# lib/Memory is ours: a plan's tables are made with its makeUniqueNoThrow (deviation 1).
set(OT_SHAPER_INCLUDE_DIR ${REPO_ROOT}/lib/OtShaper ${REPO_ROOT}/lib/Memory)

# The bidi line pass (lib/Epub/Epub/BidiLine) and what it runs on: minibidi, BidiUtils and the shaping layer, with the
# Indic module, the engine and the faces it shapes through, the paragraph store of shaped tokens and the build's cache of
# shaped words. Every target that lays out text through ParsedText lists these, so they are set before the
# subdirectories.
set(BIDI_LAYOUT_SOURCES
  ${BIDI_MARK_SOURCES}
  ${REPO_ROOT}/lib/TextShaping/TextShaping.cpp
  ${REPO_ROOT}/lib/TextShaping/HebrewShaper.cpp
  ${REPO_ROOT}/lib/TextShaping/IndicShaper.cpp
  ${REPO_ROOT}/lib/Utf8/IndicReorder.cpp
  ${OT_SHAPER_SOURCES}
  ${REPO_ROOT}/lib/EpdFont/ShapingFace.cpp
  ${REPO_ROOT}/lib/Epub/Epub/BidiLine.cpp
  ${REPO_ROOT}/lib/Epub/Epub/ShapedStore.cpp
  ${REPO_ROOT}/lib/Epub/Epub/WordShapeCache.cpp
)
# lib/GfxRenderer last, for GlyphRun.h only: a target's own GfxRenderer.h stub comes before it.
set(BIDI_LAYOUT_INCLUDES
  ${BIDI_MARK_INCLUDES}
  ${REPO_ROOT}/lib/TextShaping
  ${OT_SHAPER_INCLUDE_DIR}
  ${REPO_ROOT}/lib/EpdFont
  ${REPO_ROOT}/lib/GfxRenderer
)

# Header-only config + SIMD/scalar declarations used by GfxRenderer and PngDecoder headers.
# Placed AFTER target-local include dirs so test stubs continue to shadow real headers.
include_directories(AFTER ${REPO_ROOT}/lib/ImageOps/include)

add_library(crosspoint_test_common INTERFACE)
target_include_directories(crosspoint_test_common INTERFACE
  ${REPO_ROOT}
  ${REPO_ROOT}/lib
  # Header-only: lib/ZipFile takes its registry's lock from it.
  ${REPO_ROOT}/lib/BssMutex
  # For <TextScale.h>, which the settings, CSS and layout headers include; no other header there shares a name with a
  # test's own or a shim.
  ${REPO_ROOT}/lib/EpdFont
  # The cache cipher (lib/CacheCipher, test/cache_cipher).
  ${REPO_ROOT}/lib/CacheCipher
)
# ... and its sources, as a STATIC library: an OBJECT library's objects do not propagate
# through an INTERFACE target here, and the failure is a bare linker error with no undefined
# symbol named. One library rather than a copy per target, so the derivation pinned by
# test/cache_cipher is the same code every other suite links.
add_library(cache_cipher_host STATIC
  ${REPO_ROOT}/lib/CacheCipher/CacheCipher.cpp
  ${REPO_ROOT}/lib/CacheCipher/CacheKeys.cpp
  ${REPO_ROOT}/lib/CacheCipher/CacheCipherFile.cpp
)
target_include_directories(cache_cipher_host PUBLIC ${REPO_ROOT}/lib/CacheCipher)
target_link_libraries(crosspoint_test_common INTERFACE cache_cipher_host)
target_compile_options(crosspoint_test_common INTERFACE
  -Wall
  -Wextra
  -pedantic
)

# On Windows GNU/LLVM toolchains, statically link the C/C++ runtimes into each
# test exe. CMake does not define MINGW when this project is configured from a
# Ninja/MSYS shell with a UCRT64 compiler, so identify the compiler directly.
# Without static linkage, DLLs resolve from PATH and can come from an unrelated
# MSYS2 environment (UCRT64 versus MINGW64/MSVCRT), corrupting file/string-heavy
# tests with ABI mismatches.
if(WIN32 AND (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang"))
  target_link_options(crosspoint_test_common INTERFACE
    -static-libstdc++
    -static-libgcc
    -static
  )
endif()

enable_testing()
include(GoogleTest)

# Every trie compiled in, as before hyphenation packs: the tests that lay out German or French text keep hyphenating
# it. The firmware compiles English alone and maps the rest from the SD packs; test/hyphenation_store takes this
# definition back off to test that path.
add_compile_definitions(HYPHENATION_ALL_BUILTIN)

# ---------------------------------------------------------------------------
# Generated I18n headers
#
# lib/I18n/I18n.h includes "I18nKeys.h", which is generated by scripts/gen_i18n.py
# and gitignored. The firmware build produces it via the `pre:scripts/gen_i18n.py`
# hook in platformio.ini, so on any machine that has ever built firmware the file
# is simply there -- and a host test that needs the real StrId enum compiles
# locally while failing on a clean checkout, which is what CI always is.
#
# Generated into the BUILD tree, never into lib/I18n/. Writing there would defeat
# the firmware build's own freshness check and leave the un-stripped table in
# place, which costs flash silently (the generator only strips unused keys when
# asked, and platformio.ini asks). Keeping the two outputs apart means the host
# tests cannot influence what the firmware ships.
find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(I18N_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/I18n")
set(I18N_GENERATED_KEYS "${I18N_GENERATED_DIR}/I18nKeys.h")
# The generator writes the string blob alongside the keys. Declared as an OUTPUT below so a test
# that needs the real strings (rather than just the StrId enum) can list it as a source: CMake
# rejects a source that does not exist at CONFIGURE time unless it knows something generates it,
# and these files are gitignored -- so a tree that has ever built configures fine while a clean
# clone, i.e. CI, fails.
set(I18N_GENERATED_STRINGS "${I18N_GENERATED_DIR}/I18nStrings.cpp")

file(GLOB I18N_TRANSLATION_FILES "${REPO_ROOT}/lib/I18n/translations/*.yaml")
# ...and the past releases' slot layouts it emits the conversion tables from.
file(GLOB I18N_LEGACY_LAYOUTS "${REPO_ROOT}/lib/I18n/legacy/*.keys")
# gen_i18n.py also checks every translation against the UI font headers.
file(GLOB I18N_UI_FONT_HEADERS "${REPO_ROOT}/lib/EpdFont/builtinFonts/*.h")

add_custom_command(
  OUTPUT ${I18N_GENERATED_KEYS} ${I18N_GENERATED_STRINGS}
  COMMAND ${CMAKE_COMMAND} -E make_directory ${I18N_GENERATED_DIR}
  COMMAND ${Python3_EXECUTABLE} ${REPO_ROOT}/scripts/gen_i18n.py
          ${REPO_ROOT}/lib/I18n/translations ${I18N_GENERATED_DIR}
  DEPENDS ${REPO_ROOT}/scripts/gen_i18n.py ${I18N_TRANSLATION_FILES} ${I18N_LEGACY_LAYOUTS}
          ${REPO_ROOT}/lib/EpdFont/scripts/ui_font_coverage.py ${I18N_UI_FONT_HEADERS}
  COMMENT "Generating I18n headers for host tests"
  VERBATIM
)

# A custom TARGET, not just the custom command's output: a target-level dependency
# is the mechanism that reliably orders across directories. (add_dependencies on an
# INTERFACE library would not -- an interface target has no build rule of its own,
# so the ordering does not reach the consumer's compile step.)
add_custom_target(i18n_generated DEPENDS ${I18N_GENERATED_KEYS} ${I18N_GENERATED_STRINGS})

# A tree that has built firmware has a second I18nKeys.h, the firmware's in lib/I18n: without the keys no code uses, and
# as old as the last `pio run`, so its StrIds can differ from the ones here. A suite that took that one, or both, failed
# with its IDs off by a few. So every target gets both of these, and a suite that reads I18n.h or I18nKeys.h adds nothing:
#   - the generated folder ahead of its own include folders, lib/I18n among them;
#   - its compile after the generator. In a new build tree the header is not there yet, and lib/I18n's would be found.
# The includes in lib/I18n itself are in angle brackets for the same reason. CI puts files that do not compile where the
# firmware's are, so a suite that reads them all the same fails there.
include_directories(BEFORE ${I18N_GENERATED_DIR})

function(compile_after_i18n_generated dir)
  get_property(targets DIRECTORY ${dir} PROPERTY BUILDSYSTEM_TARGETS)
  foreach(target IN LISTS targets)
    get_target_property(type ${target} TYPE)
    if(type MATCHES "^(EXECUTABLE|STATIC_LIBRARY|SHARED_LIBRARY|MODULE_LIBRARY|OBJECT_LIBRARY)$")
      add_dependencies(${target} i18n_generated)
    endif()
  endforeach()
  get_property(subdirs DIRECTORY ${dir} PROPERTY SUBDIRECTORIES)
  foreach(subdir IN LISTS subdirs)
    compile_after_i18n_generated(${subdir})
  endforeach()
endfunction()
# Deferred to the end of this file, when every suite below has its targets.
cmake_language(DEFER CALL compile_after_i18n_generated ${CMAKE_CURRENT_SOURCE_DIR})

add_subdirectory(${REPO_ROOT}/lib/SaxParser ${CMAKE_CURRENT_BINARY_DIR}/SaxParser)

add_subdirectory(buffered_io)
add_subdirectory(bounded_text)
add_subdirectory(dont_fragment)
add_subdirectory(cache_cipher)
add_subdirectory(natural_sort)
add_subdirectory(home_clock_cadence)
add_subdirectory(wifi_session_verdict)
add_subdirectory(wifi_network_edit)
add_subdirectory(wifi_join_tally)
add_subdirectory(wifi_join_verdict)
add_subdirectory(wifi_scan_retry)
add_subdirectory(wifi_fallback)
add_subdirectory(sidecar_files)
add_subdirectory(book_cache)
add_subdirectory(book_reader_overrides)
add_subdirectory(book_reader_settings)
add_subdirectory(book_relocation)
add_subdirectory(reading_profiles)
add_subdirectory(reading_profile_choice)
add_subdirectory(file_replace)
add_subdirectory(folder_replace)
add_subdirectory(book_details_cache)
add_subdirectory(timezone)
add_subdirectory(path_containment)
add_subdirectory(attachment_header)
add_subdirectory(multipart_route)
add_subdirectory(protected_paths)
add_subdirectory(webdav_handler)
add_subdirectory(firmware_board_tag)
add_subdirectory(upload_buffer)
add_subdirectory(cover_grid_layout)
add_subdirectory(finished_cover_mark)
add_subdirectory(cover_thumb_loader)
add_subdirectory(carousel_cover_layout)
add_subdirectory(home_tiles_layout)
add_subdirectory(card_text_fit)
add_subdirectory(list_grammar)
add_subdirectory(double_action_wait)
add_subdirectory(press_gesture)
add_subdirectory(wake_gate)
add_subdirectory(inline_list_function_ref)
add_subdirectory(keyboard_layouts)
add_subdirectory(password_mask)
add_subdirectory(entry_field_line)
add_subdirectory(link_marker_match)
add_subdirectory(differential_rounding)
add_subdirectory(hyphenation_eval)
add_subdirectory(hyphenation_store)
add_subdirectory(hyphenation_packs)
add_subdirectory(url_utils)
add_subdirectory(http_range)
add_subdirectory(range_download)
add_subdirectory(release_json_parser)
add_subdirectory(streaming_json_parser)
add_subdirectory(sax_parser)
add_subdirectory(opds_parser)
add_subdirectory(obfuscation)
add_subdirectory(tls_policy)
add_subdirectory(clock_authority)
add_subdirectory(clock_keep)
add_subdirectory(http_date)
add_subdirectory(log_spool)
add_subdirectory(network_test_handshake)
add_subdirectory(decimal_format)
add_subdirectory(opds_format_label)
add_subdirectory(line_index)
add_subdirectory(reader_build_slice)
add_subdirectory(epub_benchmark)
add_subdirectory(footnote_shape)
add_subdirectory(css_gaps)
add_subdirectory(epub_css)
add_subdirectory(epub_opf)
add_subdirectory(boot_diag_ring)
add_subdirectory(boot_phase_order)
add_subdirectory(image_dimensions_guard)
add_subdirectory(image_scale)
add_subdirectory(text_scale)
add_subdirectory(byte_size)
add_subdirectory(ascii_parse)
add_subdirectory(release_version)
add_subdirectory(idf_printf_shim)
add_subdirectory(sdmmc_settings_once)
add_subdirectory(fixed_decimal)
add_subdirectory(progress_ppb)
add_subdirectory(word_size_layout)
add_subdirectory(text_block_range)
add_subdirectory(token_boundary)
add_subdirectory(cjk_line_break)
add_subdirectory(cjk_layout)
add_subdirectory(typography)
add_subdirectory(txt_scan)
add_subdirectory(md_html)
add_subdirectory(zip_entry_reader)
add_subdirectory(book_protection)
add_subdirectory(lcp_loan)
add_subdirectory(koreader_document_id)
# After zip_entry_reader: reuses its inflate_reader_host target.
add_subdirectory(png_decoder)
# After zip_entry_reader: reuses its inflate_reader_host target.
add_subdirectory(book_metadata_cache)
add_subdirectory(uzlib_lzcopy)
add_subdirectory(sdfat_alloc)
add_subdirectory(hal_gpio)
add_subdirectory(hal_storage)  # after sdfat_alloc: links its sdfat_host
add_subdirectory(font_group_stream)
add_subdirectory(font_cache_manager)  # after font_group_stream: links its uzlib_font_ring
add_subdirectory(gif_decoder)
add_subdirectory(jpeg_decoder)
add_subdirectory(serial_transfer)
add_subdirectory(serial_transfer_device)
add_subdirectory(serial_line_buffer)
add_subdirectory(serial_command_grammar)
add_subdirectory(idle_gate)
add_subdirectory(panel_probe_text)
add_subdirectory(chip_lock)
add_subdirectory(half_settle_plan)
add_subdirectory(refresh_policy)
add_subdirectory(panel_rest)
add_subdirectory(low_battery)
add_subdirectory(page_complete)
add_subdirectory(button_press_queue)
add_subdirectory(press_spacing)
add_subdirectory(input_first)
add_subdirectory(devctl)
add_subdirectory(screenshot_request)
add_subdirectory(screenshot_name)
add_subdirectory(receive_queue_growth)
add_subdirectory(indexing_progress_gate)
add_subdirectory(opds_entry_list)
add_subdirectory(opds_filename)
add_subdirectory(opds_loan)
add_subdirectory(opds_older_copy)
add_subdirectory(epub_pipeline)
add_subdirectory(memory_arena)
add_subdirectory(chunked_vector)
add_subdirectory(sd_font_intervals)
add_subdirectory(sd_font_arena)
add_subdirectory(sd_font_kern)
add_subdirectory(touch_transform)
add_subdirectory(frame_region)
add_subdirectory(panel_corners)
add_subdirectory(button_hint_strip)
add_subdirectory(hint_layout)
add_subdirectory(list_labels)
add_subdirectory(header_layout)
add_subdirectory(server_screen_layout)
add_subdirectory(list_touch_band)
add_subdirectory(tap_targets)
add_subdirectory(tap_zones)
add_subdirectory(button_action_mirror)
add_subdirectory(touch_gate)
add_subdirectory(toggle_notice)
add_subdirectory(screen_memory)
add_subdirectory(font_size_ladder)
add_subdirectory(reader_margins)
add_subdirectory(scaled_glyph)
add_subdirectory(font_lookup)
add_subdirectory(reader_font_sizes)
add_subdirectory(reading_font_script)
add_subdirectory(language_font_choice)
add_subdirectory(pack_offer)
add_subdirectory(slider_geometry)
add_subdirectory(list_row_tap)
add_subdirectory(list_row_cache)
add_subdirectory(chapter_page_span)
add_subdirectory(image_memory_ladder)
add_subdirectory(pre_render_gate)
add_subdirectory(refresh_build_gate)
add_subdirectory(indexing_popup_gate)
add_subdirectory(popup_probe)
add_subdirectory(in_place_build_gate)
add_subdirectory(lookahead_build_through)
add_subdirectory(lookahead_pause)
add_subdirectory(carried_spine_nav)
add_subdirectory(lane_before_build)
add_subdirectory(page_gray_during_build)
add_subdirectory(gray_area_finder)
add_subdirectory(on_off_override)
add_subdirectory(reader_image_mode)
add_subdirectory(displayed_page)
add_subdirectory(aa_settle)
add_subdirectory(settings_grouping)
add_subdirectory(setting_info_options)
add_subdirectory(button_action_options)
add_subdirectory(epub_progress_record)
add_subdirectory(home_menu)
add_subdirectory(file_menu_rows)
add_subdirectory(home_book_options)
add_subdirectory(bookmarks)
add_subdirectory(reading_session)
add_subdirectory(spine_size_lookup)
add_subdirectory(ui_font_ladder)
add_subdirectory(unicode_space)
add_subdirectory(text_truncation)
add_subdirectory(text_wrap)
add_subdirectory(default_ignorable)
add_subdirectory(minibidi)
add_subdirectory(minibidi_arabic)
add_subdirectory(text_shaping)
add_subdirectory(bidi_line)
add_subdirectory(script_bytes)
add_subdirectory(arabic_text)
add_subdirectory(indic_text)
add_subdirectory(ot_shaper)
add_subdirectory(ot_shaper_port)
add_subdirectory(utf8_compose)
add_subdirectory(utf8_lower)
add_subdirectory(adaptive_tone)
add_subdirectory(sleep_equalize_blend)
add_subdirectory(gray8_writer)
add_subdirectory(glyph_blit)
add_subdirectory(bayer_dither)
add_subdirectory(gray_level_plan)
add_subdirectory(image_polarity)
add_subdirectory(dark_mode)
add_subdirectory(reading_pace)
add_subdirectory(reading_stats_limits)
add_subdirectory(text_anti_aliasing)
add_subdirectory(reader_gray_canvas)
add_subdirectory(glyph_fallback)
add_subdirectory(glyph_provider)
add_subdirectory(fallback_face_provider)  # after font_group_stream: links its uzlib_font_ring
add_subdirectory(cjk_ui_pack)  # likewise
add_subdirectory(keyboard_labels)
add_subdirectory(light_drawer_layout)
add_subdirectory(ui_faces)
add_subdirectory(body_text)
add_subdirectory(confirm_dialog)
add_subdirectory(layout_preview_pages)
add_subdirectory(reader_bars_layout)
add_subdirectory(reader_layout_controls)
add_subdirectory(ui_face_scripts)
add_subdirectory(ui_shaped_text)  # after font_group_stream: links its uzlib_font_ring
add_subdirectory(ui_font_compression)  # likewise
add_subdirectory(flash_lang_partition)  # likewise
add_subdirectory(i18n_lang_pack)  # likewise
add_subdirectory(flash_area)
add_subdirectory(flash_area_region)
add_subdirectory(flash_area_select)
add_subdirectory(flash_layout_notice)
add_subdirectory(update_trial)
add_subdirectory(glyph_store)
add_subdirectory(ttf_rasterizer)
add_subdirectory(ttf_font)
# After zip_entry_reader: reuses its inflate_reader_host target and HalStorage shim.
add_subdirectory(dictionary)
add_subdirectory(reading_stats)
add_subdirectory(recent_books)
add_subdirectory(font_manifest_parser)
add_subdirectory(font_catalog_file)
add_subdirectory(font_installer)
add_subdirectory(folder_count_memo)
add_subdirectory(folder_search)
add_subdirectory(next_book_search)
add_subdirectory(file_index)
add_subdirectory(folder_walk)
add_subdirectory(file_browser_model)
add_subdirectory(bitmap_rows)
add_subdirectory(sleep_image_placement)
add_subdirectory(status_bar_progress_text)
add_subdirectory(sleep_picture_drive)
add_subdirectory(sleep_pixel_cache_stamp)
add_subdirectory(progress_comparison)
add_subdirectory(kosync_progress_reply)
# After kosync_progress_reply: links the ArduinoJson target it fetches.
add_subdirectory(json_file)
add_subdirectory(home_layout_file)
add_subdirectory(weather_units)
add_subdirectory(date_format)
add_subdirectory(library_index)
add_subdirectory(library_freshness)
add_subdirectory(xtc_parser)
add_subdirectory(usb_link_debounce)
add_subdirectory(usb_host_return)
add_subdirectory(idle_clock)
add_subdirectory(light_sleep_gate)
add_subdirectory(ble_radio_policy)
add_subdirectory(ble_remote_keys)
add_subdirectory(standing_lend)
add_subdirectory(panic_reboot)
add_subdirectory(vertical_text)
add_subdirectory(glyph_run)
add_subdirectory(shaped_store)
add_subdirectory(word_shape_cache)
add_subdirectory(imu_motion)
add_subdirectory(plugin_relay)
add_subdirectory(plugin_events)
add_subdirectory(plugin_outbox)
