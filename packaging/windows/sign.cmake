# CPack pre- and post-build script: Authenticode-signs the Windows package when signing is set up, and does
# nothing otherwise. BELDEX_WIN_SIGN names a program called as `<program> <file>` that signs <file> in place
# (CI uses .github/sign-windows.sh with the certificate from repository secrets).
# Before packing it signs every .exe and .dll that goes into the installer and the .zip; after packing it
# signs the installer itself. Signed, timestamped files are what SmartScreen and Defender build trust on.
set(_sign "$ENV{BELDEX_WIN_SIGN}")
if(NOT _sign)
    return()
endif()
if(CPACK_PACKAGE_FILES)
    set(_files "")
    foreach(_f IN LISTS CPACK_PACKAGE_FILES)
        if(_f MATCHES "\\.exe$")
            list(APPEND _files "${_f}")
        endif()
    endforeach()
else()
    file(GLOB_RECURSE _files "${CPACK_TEMPORARY_INSTALL_DIRECTORY}/*.exe" "${CPACK_TEMPORARY_INSTALL_DIRECTORY}/*.dll")
endif()
foreach(_f IN LISTS _files)
    message(STATUS "Signing ${_f}")
    execute_process(COMMAND "${_sign}" "${_f}" RESULT_VARIABLE _rc)
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "Signing failed (${_rc}): ${_f}")
    endif()
endforeach()
