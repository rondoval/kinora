# Kinora, the player (docs/architecture.md sections 6 to 11).  MPL-2.0.

add_executable(Kinora
    main.c
    film_time.c
    file_read.c
    wake_timer.c
    engine/clock.c
    engine/queue.c
    engine/skip.c
    engine/engine.c
    engine/engine_task.c
    engine/engine_command.c
    engine/engine_film.c
    engine/engine_tracks.c
    engine/engine_variant.c
    engine/engine_reader.c
    engine/engine_reader_process.c
    engine/engine_buffer.c
    engine/engine_video.c
    engine/engine_pictures.c
    engine/engine_audio.c
    engine/engine_stats.c
    engine/engine_stats_text.c
    engine/engine_failure.c
    audio/audio_out.c
    audio/audio_ring.c
    audio/audio_place.c
    audio/audio_low.c
    audio/audio_device.c
    audio/audio_unit.c
    display/display.c
    display/display_format.c
    display/display_window.c
    display/display_screen.c
    display/display_layer.c
    display/display_plane.c
    display/display_box.c
    display/display_refusal.c
    subtitles/subtitles.c
    subtitles/subtitles_cues.c
    subtitles/subtitles_text.c
    subtitles/subtitles_font.c
    subtitles/subtitles_plane.c
    subtitles/subtitles_layout.c
    subtitles/subtitles_stack.c
    subtitles/subtitles_write.c
    subtitles/subtitles_panel.c
    gui/gui.c
    gui/gui_controls.c
    gui/gui_input.c
    gui/gui_menu.c
    gui/gui_place.c
    gui/gui_screen.c
    gui/gui_playlist_window.c
    gui/gui_settings_window.c
    gui/gui_ask.c
    gui/gui_requester.c
    gui/gui_gadgets.c
    gui/gui_film.c
    gui/gui_tracks.c
    gui/gui_options.c
    gui/gui_rexx.c
    gui/gui_rexx_player.c
    gui/gui_rexx_options.c
    gui/gui_wb.c
    gui/gui_playlist.c
    gui/film_name.c
    gui/settings.c
    ${CMAKE_SOURCE_DIR}/parsers/playlist.c
    ${CMAKE_SOURCE_DIR}/parsers/subrip.c
    ${CMAKE_SOURCE_DIR}/parsers/text.c
    ${CMAKE_SOURCE_DIR}/parsers/utf8.c
    ${CMAKE_SOURCE_DIR}/parsers/languages.c
)
target_compile_options(Kinora PRIVATE ${KINORA_COMPILE_OPTIONS})
option(KINORA_TRACE "The engine's perf slots on Emu68's debug port (engine/trace.h); never for a release" OFF)
if(KINORA_TRACE)
    target_sources(Kinora PRIVATE engine/trace.c)
    target_compile_definitions(Kinora PRIVATE KINORA_TRACE DEBUG_SINK PROFILE)
    target_link_libraries(Kinora PRIVATE Emu68Common::common)
endif()
target_include_directories(Kinora PRIVATE ${CMAKE_SOURCE_DIR}/include ${CMAKE_BINARY_DIR}/generated/include ${CMAKE_SOURCE_DIR}/parsers)
add_dependencies(Kinora demuxer_sfd_headers audiocodec_sfd_headers)
target_link_libraries(Kinora PRIVATE Kinora::freetype)
target_link_options(Kinora PRIVATE -s)
install(TARGETS Kinora RUNTIME DESTINATION .)
# The icon is a committed file, made from dist/icons/ by make_icons.py
install(FILES ${CMAKE_SOURCE_DIR}/dist/Kinora.info DESTINATION .)
# The font subtitles are drawn with, and its licence, in the drawer Fonts beside the program
install(FILES ${CMAKE_SOURCE_DIR}/dist/fonts/DejaVuSans.ttf ${CMAKE_SOURCE_DIR}/dist/fonts/DejaVuSans.license.txt DESTINATION Fonts)
