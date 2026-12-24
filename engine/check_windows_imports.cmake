# A narrow mandatory regression for ggml-cpu's optional Windows 8+ call.
# The application distribution is additionally audited by tools/pe_audit.py.
if(NOT EXISTS "${WORKER}" OR NOT EXISTS "${OBJDUMP}")
  message(FATAL_ERROR "Expected worker and objdump paths")
endif()
execute_process(COMMAND "${OBJDUMP}" -p "${WORKER}"
  RESULT_VARIABLE _code OUTPUT_VARIABLE _imports ERROR_VARIABLE _err)
if(NOT _code EQUAL 0)
  message(FATAL_ERROR "PE import inspection failed: ${_err}")
endif()
if(_imports MATCHES "SetThreadInformation")
  message(FATAL_ERROR "Downlevel incompatibility: static SetThreadInformation import")
endif()
