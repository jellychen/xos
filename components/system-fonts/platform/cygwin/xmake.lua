target("system-fonts")
    add_files("../unix/files.cc")
    add_defines('XOS_SYSTEM_FONTS_DIRS="/cygdrive/c/Windows/Fonts","/usr/share/fonts/microsoft"')
target_end()
