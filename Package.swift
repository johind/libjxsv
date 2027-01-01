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
            sources: ["src"],
            publicHeadersPath: "include"
        ),
        .testTarget(name: "CjxsvTests", dependencies: ["Cjxsv"], path: "tests/swift"),
    ]
)
