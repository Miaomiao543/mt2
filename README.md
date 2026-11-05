# mt2

轻量级文件管理 CLI 工具，面向 Termux / Android。单文件 C++ 源码，无第三方依赖（ZIP 功能可选 libzip）。

源码仓库：[mt2](https://github.com/Miaomiao543/mt2) ｜ 二进制仓库：[mt2-bin](https://github.com/Miaomiao543/mt2-bin)

## 下载

预编译产物（ARM64 / x86_64 / ARM32，含共享库 .so）见 [mt2-bin](https://github.com/Miaomiao543/mt2-bin#readme)：

| 文件 | 架构 | 类型 |
|------|------|------|
| `mt2_v3-arm64` | ARM64 (aarch64) | 静态可执行 |
| `mt2_v4-arm64` | ARM64 (aarch64) | 静态可执行 |
| `mt2_v3-x86_64` | x86_64 | 静态可执行 |
| `mt2_arm32` | ARM 32-bit | 可执行 |
| `mt2_arm64.so` | ARM64 (aarch64) | 共享库 |
| `mt2_x86_64.so` | x86_64 | 共享库 |

## 编译

```bash
# 基础版（无 ZIP）
clang++ -Os -s -o mt2 mt2_v3.cpp

# ZIP 支持（Termux）
pkg install libzip
clang++ -Os -s -o mt2 mt2_v3.cpp -lzip

# 共享库（dlopen / JNI 用）
clang++ -fPIC -shared -Os -s -o libmt2.so mt2_so_wrapper.cpp -lzip
```

## 命令

`copy move delete list read write chmod stat grep rename replace replacedir hexdump hexwrite diff zip unzip`

示例：

```bash
mt2 copy /sdcard/a.txt /sdcard/b.txt
mt2 delete /sdcard/tmp
mt2 grep /sdcard/log.txt error
mt2 hexdump /sdcard/f.bin 256 0
mt2 zip /sdcard/out.zip /sdcard/dir -p 1234
mt2 replacedir /sdcard/src foo bar .txt -r
```

## 全局选项

```
--dry-run            预览变更而不修改文件
--force              覆盖受保护路径保护（危险）
--overwrite          覆盖已存在文件
--lang <en|zh>       设置语言（默认：zh）
--follow-symlinks    跟随符号链接
--fail-on-symlinks   遇到符号链接即失败
```

## 共享库 C API（mt2.h）

```c
const char* mt2_version(void);             // 版本字符串
int mt2_has_zip_support(void);             // 是否编译了 ZIP 支持
int mt2_exec(int argc, const char** argv); // argv 风格执行命令
int mt2_exec_str(const char* cmd_str);     // 单字符串执行，如 "copy a b"
void mt2_set_language(int lang);           // 0=中文 1=英文
const char* mt2_help(void);                // 帮助文本
```

```c
const char* argv[] = {"copy", "/sdcard/a.txt", "/sdcard/b.txt"};
mt2_exec(3, argv);
// 或
mt2_exec_str("grep /sdcard/log.txt error");
```

## Java / JNI（Mt2.java + mt2_jni.c）

把 `Mt2.java` 放到 `com/mt2/`，`libmt2.so` 放到 `jniLibs/arm64-v8a/`：

```java
Mt2.setLanguage(0);
boolean ok = Mt2.copy("/sdcard/a.txt", "/sdcard/b.txt");
int ret = Mt2.execStr("zip /sdcard/out.zip /sdcard/dir");
```

## Shizuku 辅助（mt2_sh.cpp）

独立编译的小工具，用于通过 Shizuku 获取权限执行：

```bash
clang++ -Os -s -o mt2_sh mt2_sh.cpp
mv mt2_sh $PREFIX/bin/
```

## 文件

| 文件 | 说明 |
|------|------|
| mt2_v2.cpp | v2 主程序（旧版） |
| mt2_v3.cpp | v3 主程序（当前） |
| mt2.h | 共享库 C API 头文件 |
| mt2_so_wrapper.cpp | 编译为 .so 共享库的封装层 |
| Mt2.java | Java JNI 接口类 |
| mt2_jni.c | JNI 桥接实现 |
| mt2_sh.cpp | Shizuku 权限获取辅助（独立编译） |
