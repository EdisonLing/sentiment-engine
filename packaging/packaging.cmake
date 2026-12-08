# SPDX-License-Identifier: GPL-2.0-or-later

# what goes into the release zip, and later into an installer from the same rules:
#   cmake --build --preset release
#   cpack --config build/CPackConfig.cmake -C Release
# scripts/make-package.ps1 does both, then checks the result. see docs/development/packaging.md

# the programs, next to the libobs runtime they load
install(TARGETS sentiment-launcher sentiment-engine sentiment-overlay sentiment-ctl
    RUNTIME DESTINATION bin/64bit
    CONFIGURATIONS Release
)

# libobs's runtime: its DLLs, the programs libobs starts to ask the GPU encoders what they can do
# and to write recordings, the plugins and the data. the .pdb files are for debugging and stay out
install(DIRECTORY "${SENTIMENT_LIBOBS_DIR}/bin/64bit/" DESTINATION bin/64bit
    CONFIGURATIONS Release
    PATTERN "*.pdb" EXCLUDE
)
install(DIRECTORY "${SENTIMENT_LIBOBS_DIR}/core" "${SENTIMENT_LIBOBS_DIR}/data" DESTINATION .
    CONFIGURATIONS Release
    PATTERN "*.pdb" EXCLUDE
)

# the Visual C++ runtime, so a PC without Microsoft's redistributable can start the programs
set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION bin/64bit)
set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_NO_WARNINGS ON)
include(InstallRequiredSystemLibraries)

# the licenses and where the source is: front-door files at the top of the package
install(FILES
    "${PROJECT_SOURCE_DIR}/LICENSE"
    "${PROJECT_SOURCE_DIR}/packaging/README.txt"
    "${PROJECT_SOURCE_DIR}/packaging/SOURCE.txt"
    "${PROJECT_SOURCE_DIR}/packaging/THIRD-PARTY-NOTICES.txt"
    DESTINATION .
    CONFIGURATIONS Release
)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/packaging/licenses" DESTINATION . CONFIGURATIONS Release)

set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_NAME Sentiment)
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_FILE_NAME "sentiment-${PROJECT_VERSION}-windows-x64")
set(CPACK_PACKAGE_VENDOR "Sentiment engine contributors")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
set(CPACK_PACKAGE_DIRECTORY "${CMAKE_BINARY_DIR}/package")
include(CPack)
