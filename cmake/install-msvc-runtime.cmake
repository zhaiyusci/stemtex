set(STEMTEX_MSVC_CRT_DIR "" CACHE PATH
    "Directory containing the x64 Visual C++ runtime DLLs for app-local deployment")
set(msvc_crt_dir "${STEMTEX_MSVC_CRT_DIR}")
if(NOT msvc_crt_dir AND CMAKE_CXX_COMPILER MATCHES "^(.+)/VC/Tools/MSVC/([0-9]+\\.[0-9]+)\\.[0-9]+/bin/")
  file(GLOB msvc_crt_candidates LIST_DIRECTORIES true
    "${CMAKE_MATCH_1}/VC/Redist/MSVC/${CMAKE_MATCH_2}.*/x64/Microsoft.VC*.CRT")
  if(msvc_crt_candidates)
    list(SORT msvc_crt_candidates COMPARE NATURAL ORDER DESCENDING)
    list(GET msvc_crt_candidates 0 msvc_crt_dir)
  endif()
endif()
if(NOT msvc_crt_dir AND DEFINED ENV{VCToolsRedistDir})
  file(TO_CMAKE_PATH "$ENV{VCToolsRedistDir}" msvc_redist_dir)
  file(GLOB msvc_crt_candidates LIST_DIRECTORIES true
    "${msvc_redist_dir}/x64/Microsoft.VC*.CRT")
  if(msvc_crt_candidates)
    list(GET msvc_crt_candidates 0 msvc_crt_dir)
  endif()
endif()

foreach(runtime_dll msvcp140.dll msvcp140_1.dll msvcp140_2.dll vcruntime140.dll vcruntime140_1.dll)
  if(NOT msvc_crt_dir OR NOT EXISTS "${msvc_crt_dir}/${runtime_dll}")
    install(CODE [[
      message(FATAL_ERROR "Missing x64 Visual C++ redistributable DLLs. Install the VC++ Redist component in Visual Studio or set STEMTEX_MSVC_CRT_DIR to the matching x64 CRT directory.")
    ]])
    return()
  endif()
endforeach()

# The GUI, SDK hosts and worker processes each load from their own directory.
file(GLOB msvc_crt_files LIST_DIRECTORIES false "${msvc_crt_dir}/*.dll")
install(FILES ${msvc_crt_files} DESTINATION runtime/bin/sdk)
install(FILES ${msvc_crt_files} DESTINATION runtime/bin/windows)
if(STEMTEX_BUILD_GUI)
  install(FILES ${msvc_crt_files} DESTINATION gui)
endif()
