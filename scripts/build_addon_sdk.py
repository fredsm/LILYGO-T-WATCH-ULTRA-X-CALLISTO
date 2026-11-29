"""Compile SDK adapter sources only in the explicit integration environment."""
Import("env")
env.BuildSources("$BUILD_DIR/addon_sdk_host", "$PROJECT_DIR/sdk/host")
env.BuildSources("$BUILD_DIR/addon_sdk_firmware", "$PROJECT_DIR/sdk/firmware")
