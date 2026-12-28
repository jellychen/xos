target("system-fonts")
    add_files("../unix/files.cc")
    add_defines('XOS_SYSTEM_FONTS_DIRS="/usr/lpp/X11/lib/X11/fonts","/opt/freeware/share/fonts"')
target_end()
