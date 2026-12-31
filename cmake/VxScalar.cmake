include_guard(GLOBAL)

option(VXMATH_ENABLE_X87_EMULATION "Emulate original extended arithmetic on every platform" ON)
include("${CMAKE_CURRENT_LIST_DIR}/VxFloat80.cmake")

# clang-cl permits contraction within an expression under /fp:precise.
# Keep the same intermediate stores in the library and its consumers.
function(vx_configure_rounding target scope)
    if (MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        target_compile_options(${target} ${scope} /clang:-fno-fast-math /clang:-ffp-contract=off)
    elseif (MSVC)
        target_compile_options(${target} ${scope} /fp:precise)
    else ()
        target_compile_options(${target} ${scope} -ffp-contract=off)
    endif ()
endfunction()

function(vx_configure_scalar_arithmetic target)
    get_filename_component(scalar_root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.." ABSOLUTE)
    target_include_directories(${target} PUBLIC
            $<BUILD_INTERFACE:${scalar_root}/include>
            $<INSTALL_INTERFACE:include>)
    target_compile_definitions(${target} PUBLIC
            VXMATH_ENABLE_X87_EMULATION=$<BOOL:${VXMATH_ENABLE_X87_EMULATION}>)
    target_sources(${target} PRIVATE "${scalar_root}/src/VxScalar.cpp")
    if (VXMATH_ENABLE_X87_EMULATION)
        if (NOT TARGET libx87::x87)
            add_subdirectory("${scalar_root}/deps/libx87" "${CMAKE_CURRENT_BINARY_DIR}/libx87")
        endif ()
        target_sources(${target} PRIVATE
                "${scalar_root}/src/VxFloat80.cpp"
                "${scalar_root}/src/VxParameterMath.cpp")
        target_link_libraries(${target} PRIVATE libx87::x87)
    endif ()
    vx_configure_rounding(${target} PUBLIC)
    vx_enable_float80_ipo(${target})
endfunction()

# A scalar-only provider for hosts that supply their own vector/matrix ABI.
# Its interface and numerical implementation are shared with full VxMath.
function(vx_add_scalar_arithmetic target)
    add_library(${target} STATIC)
    target_compile_features(${target} PUBLIC cxx_std_11)
    target_compile_definitions(${target} PRIVATE VX_LIB PUBLIC VXMATH_SCALAR_STATIC)
    set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    vx_configure_scalar_arithmetic(${target})
endfunction()
