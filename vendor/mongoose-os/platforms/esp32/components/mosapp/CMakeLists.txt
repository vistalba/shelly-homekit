separate_arguments(app_srcs NATIVE_COMMAND "$ENV{APP_SOURCES}")
# Weak functions need to be overridden by the ones defined elsewhere,
# which are only considered if entire library is linked.
idf_component_register(
  SRCS ${app_srcs}
  REQUIRES main
  WHOLE_ARCHIVE
)
