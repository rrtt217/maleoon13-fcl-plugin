# 测试说明

运行 `./tests/run_tests.sh` 会在 `build/test_work/` 下编译测试 `.spv`、隔离命名空间加载器 `libredirect_iso.so` 和 10 个测试可执行文件并运行。

- 默认测试 `build/libmaleoon_wrap.so`（脚本自动收集厂商库并拷贝到 `build/driver_path`）。
- 测试最终 APK 抽出的库：解压 `lib/arm64-v8a/*.so` 到 `build/apk_extracted` 后运行 `DRIVER_SO_DIR="$PWD/build/apk_extracted" ./tests/run_tests.sh`。
