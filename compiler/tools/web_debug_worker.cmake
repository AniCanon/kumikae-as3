# Optional single-file workers. The uninstrumented release worker links the regular VM dispatch loop.
set(debug_worker_sources tools/web_worker_main.cpp tools/web_worker_debug.cpp tools/web_worker_snapshot.cpp vm/interpreter_run.cpp)
set(control_js "${CMAKE_CURRENT_SOURCE_DIR}/tools/web_debug_control.js")
set(driver_js "${CMAKE_CURRENT_SOURCE_DIR}/tools/web_worker_debug_main.js")
foreach(suspension IN ITEMS jspi asyncify)
    set(target kas3_worker_debug_${suspension})
    add_executable(${target} EXCLUDE_FROM_ALL ${debug_worker_sources})
    target_link_libraries(${target} PRIVATE kas3vm)
    target_compile_definitions(${target} PRIVATE KAS3_WEB_WORKER_DEBUG)
    target_compile_options(${target} PRIVATE -fno-exceptions -fno-rtti -Wall -Wextra -Werror)
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${control_js}" "${driver_js}")
    target_link_options(${target} PRIVATE --no-entry -sSUPPORT_LONGJMP=wasm
        -sMODULARIZE=1 -sEXPORT_NAME=createKumikaeWorker -sSINGLE_FILE=1 -sENVIRONMENT=worker -sALLOW_MEMORY_GROWTH=1
        "-sEXPORTED_FUNCTIONS=_kas3_debug_jspi,_kas3_worker_open,_kas3_worker_reload,_kas3_worker_message,_kas3_worker_result,_kas3_worker_size,_kas3_worker_error,_kas3_worker_free,_malloc,_free"
        "-sEXPORTED_RUNTIME_METHODS=HEAPU8,UTF8ToString,ccall"
        "SHELL:--extern-post-js \"${control_js}\"" "SHELL:--extern-post-js \"${driver_js}\"")
    if(suspension STREQUAL "jspi")
        target_compile_definitions(${target} PRIVATE KAS3_WEB_JSPI)
        target_link_options(${target} PRIVATE -sJSPI=1 "-sJSPI_EXPORTS=kas3_worker_open,kas3_worker_reload,kas3_worker_message,kas3_worker_free")
    else()
        target_link_options(${target} PRIVATE -sASYNCIFY=1 -sASYNCIFY_STACK_SIZE=262144)
    endif()
endforeach()
if(CMAKE_CROSSCOMPILING_EMULATOR)
    add_test(NAME web_debug_controls COMMAND ${CMAKE_CROSSCOMPILING_EMULATOR} "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_web_debug_controls.js")
endif()
