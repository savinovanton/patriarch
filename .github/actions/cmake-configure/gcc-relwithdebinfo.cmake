# Set the debug level after CMake's default -g. Keep the preset's optimization,
# assertions, warning policy, link settings and test selection intact.
add_compile_options("$<$<AND:$<CONFIG:RelWithDebInfo>,$<COMPILE_LANG_AND_ID:CXX,GNU>>:-g1>")
