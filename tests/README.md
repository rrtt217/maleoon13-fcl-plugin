# 测试说明

运行 `./tests/run_tests.sh` 会在 `build/test_work/` 下编译测试 `.spv`、隔离命名空间加载器 `libredirect_iso.so` 和 11 个测试可执行文件并运行。

- 默认以**零闭源模式**测试 `build/libmaleoon_wrap.so`（`build/driver_path` 中仅放 1 个 `libmaleoon_wrap.so`，运行时通过 `sphal+fd` 直连本机系统原厂驱动）。
- 兼容测试旧版 bundled 模式：`BUNDLE_VENDOR_LIBS=1 ./tests/run_tests.sh`。
- 测试最终 APK 抽出的库：解压 `lib/arm64-v8a/*.so` 到 `build/apk_extracted` 后运行 `DRIVER_SO_DIR="$PWD/build/apk_extracted" ./tests/run_tests.sh`。
