include_guard(GLOBAL)

function(uarch_enable_sanitizers target)
  if(UARCH_ENABLE_SANITIZERS)
    set(checks -fsanitize=address,undefined)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
      # The vptr check reads type information, which -fno-rtti omits. The option must follow the group it narrows.
      list(APPEND checks -fno-sanitize=vptr)
    endif()
    list(APPEND checks -fno-sanitize-recover=all)
    target_compile_options(${target} PRIVATE ${checks} -fno-omit-frame-pointer)
    target_link_options(${target} PRIVATE ${checks})
  endif()
endfunction()
