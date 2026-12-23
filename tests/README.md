# Canvas 格式测试

独立转换测试（macOS/Linux，需要系统 zlib）：

```sh
clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
  tests/WzCanvasCodecTests.cpp -lz -o /tmp/wz-canvas-codec-tests
/tmp/wz-canvas-codec-tests
```

原版 DLL 集成测试（MinGW Win32）：

```sh
i686-w64-mingw32-g++ -std=c++17 -O1 -g -Wall -Wextra \
  -Wno-cast-function-type -static tests/CanvasFormatNativeTests.cpp \
  -loleaut32 -lole32 -luuid -o /tmp/beidou-canvas-analysis/native_tests.exe
```

在测试 EXE 同目录放入客户端原版 `PCOM.dll`、`Canvas.dll` 和 `ZLZ.dll` 的副本，
再在 Windows 或支持运行 Win32 程序的 Wine/CrossOver 中执行。不要使用 `-DNDEBUG`，
fixture 使用 assert 执行调用并检查结果。程序不会读写实际 WZ，也不会启动游戏。

该 fixture 将生产兼容层编入 EXE，通过三个已校验入口的测试跳转加载原版 DLL；
测试用跳转只适用于已知指令，不是通用 Detours 实现。它不覆盖启动时的
GetProcAddress 追踪或最终 MSVC 链接，但实际执行了原 DLL 的反序列化、存储尺寸处理、
像素读写、保存及重载，以及 ZLZ 生成的加密像素流解码。

可给 native_tests.exe 增加一个文件参数，提供物品 1050480 的 iconRaw 解压后的原始
26×31 ARGB1555 数据（1612 字节）。fixture 会构造原资源的 `(1,1)` 格式头，在原 DLL
中加载并逐行比对全部输出像素，验证高位格式头恢复，同时回归原生 magLevel 图像。

完整验证范围见根目录 `WZ_CANVAS_FORMAT_ANALYSIS.md`。

# 收包诊断测试

快照发布、读写竞争和完整长度检查（macOS/Linux）：

```sh
clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -pthread \
  tests/PacketSnapshotTests.cpp -o /tmp/ijl15-packet-snapshot-tests
/tmp/ijl15-packet-snapshot-tests
```

Windows x86 原生记录与日志检查：先完成一次项目构建，生成 WzLib 头文件，
再在 x86 Developer Command Prompt 中运行（替换生成头文件的实际目录）：

```bat
cl /nologo /std:c++17 /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS /Iezorsia /I"C:\Temp\BeiDou-ijl15-numbered\WeatherWz" tests\PacketDiagnosticsNativeTests.cpp ezorsia\PacketDiagnostics.cpp ezorsia\Logger.cpp /Fe:C:\Temp\ijl15-packet-diagnostics-tests.exe
C:\Temp\ijl15-packet-diagnostics-tests.exe
```

该检查不启动游戏，覆盖包内容复制后原缓冲区被改写、活动读取偏移、跨线程异常、
C++ 异常展开、空包、无效边界、不可读内存、65535 字节完整输出及重复内容去重。
