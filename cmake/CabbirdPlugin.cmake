# Standalone packaging helper for the Appearance Studio plugin.
# Mirrors the behavior of Cabbird's cmake/sdk/CabbirdPlugin.cmake:
#  - builds <target> as plugin.dll, staging it beside manifest.json and the
#    locales/ profile/ (and assets/, if present) data directories;
#  - output directories use $<1:...> so multi-config generators (Visual Studio)
#    do not append a per-configuration subdirectory;
#  - installs the same layout to <prefix>/Cabbird/plugins/<PACKAGE_NAME> under
#    the GameRuntime component, which tools/package.ps1 stages for release.
function(cabbird_add_plugin target)
    set(options C_ONLY NO_RELEASE)
    set(oneValueArgs MANIFEST PACKAGE_NAME OUTPUT_DIRECTORY)
    set(multiValueArgs SOURCES SHARED_ASSET)
    cmake_parse_arguments(CABBIRD "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})
    if(NOT CABBIRD_SOURCES OR NOT CABBIRD_MANIFEST)
        message(FATAL_ERROR "cabbird_add_plugin(${target}) requires SOURCES and MANIFEST")
    endif()
    if(NOT IS_ABSOLUTE "${CABBIRD_MANIFEST}")
        set(CABBIRD_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}/${CABBIRD_MANIFEST}")
    endif()
    if(NOT EXISTS "${CABBIRD_MANIFEST}")
        message(FATAL_ERROR "plugin manifest does not exist: ${CABBIRD_MANIFEST}")
    endif()
    if(NOT CABBIRD_PACKAGE_NAME)
        set(CABBIRD_PACKAGE_NAME "${target}")
    endif()
    if(NOT CABBIRD_OUTPUT_DIRECTORY)
        set(CABBIRD_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/packages/${CABBIRD_PACKAGE_NAME}")
    endif()

    add_library(${target} SHARED ${CABBIRD_SOURCES})
    target_link_libraries(${target} PRIVATE Cabbird::sdk)
    set_target_properties(${target} PROPERTIES
        PREFIX ""
        OUTPUT_NAME "plugin"
        PDB_NAME "${CABBIRD_PACKAGE_NAME}"
        RUNTIME_OUTPUT_DIRECTORY "$<1:${CABBIRD_OUTPUT_DIRECTORY}>"
        LIBRARY_OUTPUT_DIRECTORY "$<1:${CABBIRD_OUTPUT_DIRECTORY}>"
        ARCHIVE_OUTPUT_DIRECTORY "$<1:${CABBIRD_OUTPUT_DIRECTORY}>"
        PDB_OUTPUT_DIRECTORY "$<1:${CABBIRD_OUTPUT_DIRECTORY}>"
        CABBIRD_PACKAGE_NAME "${CABBIRD_PACKAGE_NAME}"
        CABBIRD_PACKAGE_DIRECTORY "${CABBIRD_OUTPUT_DIRECTORY}"
        CABBIRD_PACKAGE_MANIFEST "${CABBIRD_MANIFEST}")
    if(MSVC)
        # Matching the host's own plugin targets: plugins are manually mapped in
        # process, so avoid compiler-generated static TLS for function-local statics.
        # Incremental linking is disabled so stale .ilk state cannot retain dead
        # CRT static-TLS objects and a zombie .tls section across rebuilds.
        target_compile_options(${target} PRIVATE
            /W4
            $<$<COMPILE_LANGUAGE:CXX>:/Zc:threadSafeInit->
            $<$<COMPILE_LANGUAGE:CXX>:/permissive->)
        target_link_options(${target} PRIVATE /INCREMENTAL:NO)
        if(NOT CABBIRD_C_ONLY)
            target_compile_options(${target} PRIVATE /EHsc)
        endif()
    endif()

    get_filename_component(cabbird_package_source "${CABBIRD_MANIFEST}" DIRECTORY)
    set(cabbird_package_directory "${CABBIRD_OUTPUT_DIRECTORY}")

    # Data files staged beside the built DLL.
    set(cabbird_copy_data_command
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${cabbird_package_directory}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CABBIRD_MANIFEST}" "${cabbird_package_directory}/manifest.json")
    foreach(cabbird_data_dir IN ITEMS locales profile assets)
        if(EXISTS "${cabbird_package_source}/${cabbird_data_dir}")
            list(APPEND cabbird_copy_data_command
                COMMAND "${CMAKE_COMMAND}" -E copy_directory
                    "${cabbird_package_source}/${cabbird_data_dir}" "${cabbird_package_directory}/${cabbird_data_dir}")
        endif()
    endforeach()
    add_custom_target(${target}_package_data ALL ${cabbird_copy_data_command} VERBATIM)
    add_dependencies(${target} ${target}_package_data)

    if(CABBIRD_NO_RELEASE)
        return()
    endif()

    # Staged install layout used by tools/package.ps1 (same as Cabbird's own plugins).
    set(cabbird_install_directory "Cabbird/plugins/${CABBIRD_PACKAGE_NAME}")
    install(TARGETS ${target}
        RUNTIME DESTINATION "${cabbird_install_directory}" COMPONENT GameRuntime
        LIBRARY DESTINATION "${cabbird_install_directory}" COMPONENT GameRuntime)
    set(cabbird_install_code "
        set(_dest \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${cabbird_install_directory}\")
        execute_process(COMMAND \"${CMAKE_COMMAND}\" -E make_directory \"\${_dest}\"
            COMMAND_ERROR_IS_FATAL ANY)
        execute_process(COMMAND \"${CMAKE_COMMAND}\" -E copy_if_different
            \"${CABBIRD_MANIFEST}\" \"\${_dest}/manifest.json\"
            COMMAND_ERROR_IS_FATAL ANY)")
    foreach(cabbird_data_dir IN ITEMS locales profile assets)
        if(EXISTS "${cabbird_package_source}/${cabbird_data_dir}")
            string(APPEND cabbird_install_code "
        execute_process(COMMAND \"${CMAKE_COMMAND}\" -E copy_directory
            \"${cabbird_package_source}/${cabbird_data_dir}\" \"\${_dest}/${cabbird_data_dir}\"
            COMMAND_ERROR_IS_FATAL ANY)")
        endif()
    endforeach()
    install(CODE "${cabbird_install_code}" COMPONENT GameRuntime)
endfunction()
