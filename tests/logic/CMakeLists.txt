# The logic tier's program (docs/architecture.md, section 13): sources of Kinora's built as a CLI program for
# vamos on the host, never installed (emu68-common's emu68_logic_program()). It includes the source under
# test, so its static data is in reach. Under vamos nothing answers at the debug port, so it is built
# without debug output, whatever EMU68_DEBUG_BACKEND says.
emu68_logic_program(LogicMemory
    SOURCES memory.c
    INCLUDES ${CMAKE_SOURCE_DIR}/include ${CMAKE_SOURCE_DIR}/videocodec-ffmpeg
    OPTIONS ${KINORA_COMPILE_OPTIONS})
