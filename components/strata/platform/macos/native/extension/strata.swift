/**
 * @file strata.swift
 * @brief Register the Objective-C++ file system with ExtensionFoundation.
 */

import ExtensionFoundation
import FSKit

@main
struct StrataExtension: UnaryFileSystemExtension {
    var fileSystem: NXRStrataFileSystem {
        NXRStrataFileSystem()
    }
}
