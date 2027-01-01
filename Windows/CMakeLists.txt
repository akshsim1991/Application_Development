# Feather PDF for Windows: the Win32 screens in src/, the PDF engine in ../shared, the setup program in installer/.
set(PDFIUM_DIR "${CMAKE_SOURCE_DIR}/third_party/pdfium")
set(SHARED "${CMAKE_SOURCE_DIR}/shared")

add_executable(FeatherPDF WIN32
  src/main.cpp
  ${SHARED}/pdfium_api.cpp
  ${SHARED}/document.cpp
  ${SHARED}/flate.cpp
  ${SHARED}/filename.cpp
  ${SHARED}/type3font.cpp
  src/viewer.cpp
  src/sidebar.cpp
  ${SHARED}/annot.cpp
  src/formdialog.cpp
  src/commentsdlg.cpp
  ${SHARED}/pageobjects.cpp
  ${SHARED}/equation.cpp
  ${SHARED}/mathfonts.cpp
  ${SHARED}/exporter.cpp
  ${SHARED}/slides.cpp
  src/speech.cpp
  ${SHARED}/redact.cpp
  ${SHARED}/blur.cpp
  ${SHARED}/sensitive.cpp
  ${SHARED}/search.cpp
  ${SHARED}/splitmerge.cpp
  ${SHARED}/textdiff.cpp
  ${SHARED}/attach.cpp
  ${SHARED}/webview.cpp
  ${SHARED}/access.cpp
  ${SHARED}/tagging.cpp
  ${SHARED}/impose.cpp
  ${SHARED}/einvoice.cpp
  ${SHARED}/xmlread.cpp
  ${SHARED}/review.cpp
  ${SHARED}/readaloud.cpp
  ${SHARED}/formcalc.cpp
  ${SHARED}/compress.cpp
  ${SHARED}/protect.cpp
  ${SHARED}/ocr.cpp
  ${SHARED}/sign.cpp
  src/sigpad.cpp
  ${SHARED}/outline.cpp
  ${SHARED}/foldersearch.cpp
  ${SHARED}/batch.cpp
  ${SHARED}/formcreate.cpp
  ${SHARED}/formdata.cpp
  ${SHARED}/visualdiff.cpp
  ${SHARED}/textpdf.cpp
  ${SHARED}/topdf.cpp
  ${SHARED}/sanitize.cpp
  ${SHARED}/picture.cpp
  src/printing.cpp
  ${SHARED}/pdfa.cpp
  ${SHARED}/fontlist.cpp
  src/inlineedit.cpp
  ${SHARED}/contentgen.cpp
  ${SHARED}/buildinfo.cpp
  src/icons.cpp
  src/startpage.cpp
  ${SHARED}/tables.cpp
  ${SHARED}/headfoot.cpp
  ${SHARED}/platform.cpp
  ${SHARED}/selftest.cpp
  ${SHARED}/cli.cpp
  ${SHARED}/crypto.cpp
  ${SHARED}/image.cpp
  src/hfdialog.cpp
  src/eqeditor.cpp
  src/themeui.cpp
  src/settingsdlg.cpp
  src/tableeditor.cpp
  src/updater.cpp
  src/officepdf.cpp
  src/scan.cpp
  ${SHARED}/update.cpp
  resources/FeatherPDF.rc)

target_include_directories(FeatherPDF PRIVATE src "${SHARED}" "${PDFIUM_DIR}/include" "${CMAKE_BINARY_DIR}")
target_compile_definitions(FeatherPDF PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
  FEATHER_VERSION="${PROJECT_VERSION}" FEATHER_CODENAME="${FEATHER_CODENAME}")   # (the numbers: buildinfo.h, written by cmake/buildinfo.cmake)
add_dependencies(FeatherPDF buildinfo)
# The programs stay in the top of the build folder, where the tests and the installer look for them.
set_target_properties(FeatherPDF PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set_source_files_properties(resources/FeatherPDF.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/buildinfo.h")
# Optional OCR engine (scripts/build-tesseract.sh). Without it the app builds and OCR reports that it is unavailable.
set(TESS_DIR "${CMAKE_SOURCE_DIR}/third_party/tesseract")
if(EXISTS "${TESS_DIR}/lib/libtesseract.a")
  target_compile_definitions(FeatherPDF PRIVATE FEATHER_OCR=1)
  target_include_directories(FeatherPDF PRIVATE "${TESS_DIR}/include")
  target_link_libraries(FeatherPDF PRIVATE "${TESS_DIR}/lib/libtesseract.a" "${TESS_DIR}/lib/libleptonica.a" ws2_32)
  add_custom_command(TARGET FeatherPDF POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${TESS_DIR}/tessdata" "$<TARGET_FILE_DIR:FeatherPDF>/tessdata"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${TESS_DIR}/licenses" "$<TARGET_FILE_DIR:FeatherPDF>/licenses")
endif()

target_link_libraries(FeatherPDF PRIVATE user32 gdi32 gdiplus msimg32 uuid bcrypt crypt32 ncrypt cryptui comdlg32 shell32 comctl32 ole32 oleaut32 uxtheme dwmapi winspool winhttp shlwapi)

if(MINGW)
  target_link_options(FeatherPDF PRIVATE -municode -static -static-libgcc -static-libstdc++)
endif()

# The user guide sits next to the exe (Help: User guide, F1).
add_custom_command(TARGET FeatherPDF POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/docs/Feather PDF User Guide.pdf" "$<TARGET_FILE_DIR:FeatherPDF>/Feather PDF User Guide.pdf")
# Ship pdfium.dll and the licenses next to the exe (the exe finds them there at run time).
add_custom_command(TARGET FeatherPDF POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PDFIUM_DIR}/bin/pdfium.dll" "$<TARGET_FILE_DIR:FeatherPDF>"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PDFIUM_DIR}/licenses" "$<TARGET_FILE_DIR:FeatherPDF>/licenses")

# ---- File Explorer's Windows 11 menu: the "Combine into one PDF" command (shellext/shellext.cpp), declared by a sparse
# package (shellext/make-package.py: FeatherPDF.msix and the certificate it is signed with, made at each build) ----
add_library(FeatherPDFShell SHARED shellext/shellext.cpp shellext/shellext.def)
set_target_properties(FeatherPDFShell PROPERTIES PREFIX "" OUTPUT_NAME "FeatherPDFShell" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_link_libraries(FeatherPDFShell PRIVATE ole32 shell32 shlwapi uuid)
if(MINGW)
  target_link_options(FeatherPDFShell PRIVATE -s -static -static-libgcc -static-libstdc++)
endif()
add_dependencies(FeatherPDF FeatherPDFShell)

# ---- the Office add-in (officeaddin/addin.cpp): a Create PDF button in Word, Excel and PowerPoint; 64-bit here, and the
# 32-bit one for 32-bit Office with the 32-bit compiler. Feather PDF registers the one that matches the Office installed.
add_library(FeatherPDFOffice64 SHARED officeaddin/addin.cpp officeaddin/addin.def)
set_target_properties(FeatherPDFOffice64 PROPERTIES PREFIX "" OUTPUT_NAME "FeatherPDFOffice64" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_compile_definitions(FeatherPDFOffice64 PRIVATE UNICODE _UNICODE)
target_link_libraries(FeatherPDFOffice64 PRIVATE ole32 oleaut32 shell32 user32 uuid)
if(MINGW)
  target_link_options(FeatherPDFOffice64 PRIVATE -s -static -static-libgcc -static-libstdc++)
  find_program(MINGW32_CXX NAMES i686-w64-mingw32-g++-posix i686-w64-mingw32-g++)
  if(MINGW32_CXX)
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/FeatherPDFOffice32.dll"
      COMMAND "${MINGW32_CXX}" -std=c++17 -O2 -shared -DUNICODE -D_UNICODE -s -static -static-libgcc -static-libstdc++
              -o "${CMAKE_BINARY_DIR}/FeatherPDFOffice32.dll" "${CMAKE_CURRENT_SOURCE_DIR}/officeaddin/addin.cpp"
              "${CMAKE_CURRENT_SOURCE_DIR}/officeaddin/addin.def" -lole32 -loleaut32 -lshell32 -luser32 -luuid
      DEPENDS officeaddin/addin.cpp officeaddin/addin.def
      COMMENT "The 32-bit Office add-in")
    add_custom_target(FeatherPDFOffice32 ALL DEPENDS "${CMAKE_BINARY_DIR}/FeatherPDFOffice32.dll")
    add_dependencies(FeatherPDF FeatherPDFOffice32)
  endif()
endif()
add_dependencies(FeatherPDF FeatherPDFOffice64)

# ---- the installer: a setup program with the files packed into it (installer/README in installer/pack.py) ----
add_executable(FeatherPDFSetup WIN32 installer/setup.cpp installer/inflate.cpp installer/setup.rc)
target_include_directories(FeatherPDFSetup PRIVATE installer src "${CMAKE_BINARY_DIR}")
target_compile_definitions(FeatherPDFSetup PRIVATE UNICODE _UNICODE NOMINMAX)
add_dependencies(FeatherPDFSetup buildinfo)
set_target_properties(FeatherPDFSetup PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set_source_files_properties(installer/setup.rc PROPERTIES OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/buildinfo.h")
target_link_libraries(FeatherPDFSetup PRIVATE user32 gdi32 gdiplus shell32 ole32 oleaut32 comctl32 uuid dwmapi advapi32 crypt32)
if(MINGW)
  target_link_options(FeatherPDFSetup PRIVATE -municode -static -static-libgcc -static-libstdc++)
endif()
# `ninja installer` writes dist/FeatherPDF-Setup-<version>.exe
find_package(Python3 COMPONENTS Interpreter)
set(SETUP_OUT "${CMAKE_SOURCE_DIR}/dist/FeatherPDF-Setup-${PROJECT_VERSION}.exe")
add_custom_target(installer
  COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/dist"
  COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/shellext/make-package.py" "${PROJECT_VERSION}" "$<TARGET_FILE_DIR:FeatherPDF>"
  COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/installer/pack.py" "$<TARGET_FILE_DIR:FeatherPDF>" "$<TARGET_FILE:FeatherPDFSetup>" "${SETUP_OUT}"
  DEPENDS FeatherPDF FeatherPDFSetup FeatherPDFShell FeatherPDFOffice64
  COMMENT "Packing the installer")
