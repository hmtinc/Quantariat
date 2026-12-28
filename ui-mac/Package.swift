// swift-tools-version: 5.10
import PackageDescription

let package = Package(
    name: "QuantariatApp",
    platforms: [
        .macOS(.v14)
    ],
    products: [
        .executable(name: "QuantariatApp", targets: ["QuantariatApp"])
    ],
    targets: [
        .executableTarget(
            name: "QuantariatApp",
            path: "Sources/QuantariatApp",
            resources: [
                .copy("Resources")
            ]
        ),
        .testTarget(
            name: "QuantariatAppTests",
            dependencies: ["QuantariatApp"],
            path: "Tests/QuantariatAppTests"
        )
    ]
)
