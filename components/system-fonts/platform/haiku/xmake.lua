target("system-fonts")
    add_files("../unix/files.cc")
    add_defines('XOS_SYSTEM_FONTS_DIRS="/boot/system/data/fonts","/boot/system/non-packaged/data/fonts","/boot/home/config/data/fonts","/boot/home/config/non-packaged/data/fonts"')
target_end()
