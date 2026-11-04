idf_component_register(SRCS "ObdCore.cpp" INCLUDE_DIRS ".")
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
