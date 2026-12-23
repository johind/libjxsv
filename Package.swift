// swift-tools-version: 6.0
import PackageDescription

let package = Package(
    name: "libjxsv",
    platforms: [.macOS(.v13), .iOS(.v16)],
    products: [
        .library(name: "Cjxsv", targets: ["Cjxsv"]),
    ],
    targets: [
        .target(
            name: "Cjxsv",
            path: ".",
            exclude: [
                "cmake",
                "docs",
                "examples",
                "fuzz",
                "tests",
            ],
            sources: ["src"],
            publicHeadersPath: "include",
            cSettings: [
                .define("JXSV_BUILDING_LIBRARY"),
            ]
        ),
    ]
)
