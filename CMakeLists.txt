cmake_minimum_required(VERSION 3.22)

project(PlethoraSampler VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Load the React UI from the Vite dev server (http://localhost:5173) instead of the
# copy embedded in the plugin. Gives hot reload while working on the UI.
option(PLETHORA_UI_DEV_SERVER "Load the UI from the Vite dev server" OFF)

# JUCE looks for the WebView2 SDK here (downloaded by scripts/fetch-webview2.ps1).
set(JUCE_WEBVIEW2_PACKAGE_LOCATION "${CMAKE_CURRENT_SOURCE_DIR}/external/webview2"
    CACHE PATH "Folder containing the Microsoft.Web.WebView2 package")

add_subdirectory(external/JUCE)
add_subdirectory(engine)
add_subdirectory(plugin)
add_subdirectory(tools)
