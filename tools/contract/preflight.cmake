# The plugin's check task expects 42. A mere validation must never evaluate it.
set(nodes [[{"0":{"type":"int","value":"1"},"1":{"type":"twice"},"2":{"type":"check"}}]])
set(input [["0":{"source":0,"target":1,"source_output":0,"target_input":0},]])
set(output [["1":{"source":1,"target":2,"source_output":0,"target_input":0}]])

function(check_command command expected)
  file(WRITE graph.json
    "{\"workflow\":{\"nodes\":${nodes},\"edges\":{${input}${output}}}}")
  execute_process(COMMAND "${CLI}" -p "${PLUGIN}" "${command}" graph.json
    RESULT_VARIABLE status)
  if(NOT "${status}" STREQUAL "${expected}")
    message(FATAL_ERROR "${command} returned ${status}, expected ${expected}")
  endif()
endfunction()

check_command(validate 0)
check_command(run 1)
unset(input)
check_command(validate 1)
