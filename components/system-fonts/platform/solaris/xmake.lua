target("system-fonts")
    add_files("../unix/files.cc")
    add_defines('XOS_SYSTEM_FONTS_DIRS="/usr/openwin/lib/X11/fonts","/usr/X11/lib/X11/fonts"')
target_end()
