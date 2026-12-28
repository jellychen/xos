target("system-fonts")
    add_files("../unix/files.cc")
    add_defines('XOS_SYSTEM_FONTS_DIRS="/usr/X11R6/lib/X11/fonts","/usr/share/texmf/fonts/opentype","/usr/share/texmf/fonts/truetype"')
target_end()
