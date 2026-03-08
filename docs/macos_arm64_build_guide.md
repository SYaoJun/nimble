# Nimble macOS ARM64 (Apple Silicon) 编译适配指南

本文档记录了在 macOS ARM64 (Apple M1/M2) 平台上编译 Nimble 项目遇到的所有问题及其修复方法。适用于全新克隆的仓库。

**测试环境**：macOS + Apple M1, Xcode CommandLineTools (MacOSX SDK 26.2), C++20, Homebrew 依赖

---

## 前置依赖 (Homebrew)

```bash
brew install glog gflags folly fmt double-conversion boost thrift snappy lz4 zstd protobuf \
             openssl libevent re2 abseil flatbuffers flex libsodium
```

> **重要**：如果系统安装了 `apache-arrow`，必须先 unlink，否则系统 Arrow 头文件会和项目 bundled 的 Arrow 18 冲突：
> ```bash
> brew unlink apache-arrow
> ```

> **flex**：Homebrew 安装的 flex 是 keg-only，需要确保 CMake 能找到它。如果提示 `FLEX_INCLUDE_DIR NOTFOUND`，清除 CMake 缓存重试即可（Homebrew 的 flex 路径会自动被系统检测到）。

---

## 问题清单与修复

### 1. Boost 目标重复定义

**文件**：`velox/CMake/resolve_dependency_modules/boost/CMakeLists.txt`

**现象**：`add_library cannot create ALIAS target "Boost::headers" because another target with that name already exists`

**原因**：Boost 的 CMake 模块被多次 include，导致 alias target 重复创建。

**修复**：在文件顶部（`cmake_minimum_required` 之后）添加 guard：

```cmake
if(TARGET Boost::headers)
  return()
endif()
```

---

### 2. 缺少 Boost 组件（regex 等）

**文件**：`CMakeLists.txt`（项目根目录）

**现象**：链接阶段找不到 `Boost::regex` 等目标（folly 依赖）。

**修复**：扩展 `BOOST_INCLUDE_LIBRARIES` 列表：

```cmake
# 原始
set(BOOST_INCLUDE_LIBRARIES algorithm context filesystem program_options)

# 修改为
set(BOOST_INCLUDE_LIBRARIES algorithm atomic context date_time filesystem program_options regex system thread)
```

---

### 3. 缺少 Protobuf 依赖

**文件**：`CMakeLists.txt`（项目根目录）

**现象**：链接阶段找不到 `protobuf::libprotobuf`。

**修复**：在 `add_subdirectory` 调用之前添加：

```cmake
velox_resolve_dependency(Protobuf 3.21.7 REQUIRED)
include_directories(${Protobuf_INCLUDE_DIRS})
```

---

### 4. Arrow Testing 构建失败（boost/process/v2.hpp）

**文件**：`velox/CMake/resolve_dependency_modules/arrow/CMakeLists.txt`

**现象**：编译 bundled Arrow 时找不到 `boost/process/v2.hpp`（系统 Boost 1.90 头文件路径结构变更）。

**修复**：禁用 Arrow Testing：

1. 将 `ARROW_TESTING=ON` 改为 `ARROW_TESTING=OFF`
2. 移除 `arrow_testing` 相关的 target 定义和 `libarrow_testing.a` 的 BUILD_BYPRODUCTS 引用

---

### 5. glog 0.7+ 兼容性（GLOG_EXPORT 未定义）

**文件**：`velox/CMake/Findglog.cmake`

**现象**：`'GLOG_EXPORT' is not defined` 编译错误。glog 0.7+ 需要定义 `GLOG_USE_GLOG_EXPORT` 宏。

**修复**：在 `Findglog.cmake` 中找到创建 `glog::glog` target 的位置，添加：

```cmake
set_property(TARGET glog::glog APPEND PROPERTY
  INTERFACE_COMPILE_DEFINITIONS "GLOG_USE_GLOG_EXPORT")
```

---

### 6. 缺少 `<unistd.h>` 包含

**文件**：
- `velox/velox/common/base/Fs.cpp` — 需要 `mkdtemp`/`mkstemp`
- `velox/velox/common/process/ThreadDebugInfo.cpp` — 需要 `STDERR_FILENO`/`write`

**修复**：在这两个文件中添加：

```cpp
#include <unistd.h>
```

---

### 7. folly Symbolizer 不支持 macOS

**文件**：`dwio/nimble/common/NimbleException.cpp`

**现象**：`folly::symbolizer::Symbolizer` 依赖 ELF/DWARF 格式，macOS 使用 Mach-O 格式，不可用。

**修复**：用条件编译包裹 symbolizer 相关代码（约在第 131-147 行）：

```cpp
#if FOLLY_HAVE_ELF && FOLLY_HAVE_DWARF
  // ... symbolizer code ...
#endif
```

---

### 8. 缺少 aarch64 BMI2 指令兼容层

**文件**：需新建 `dwio/nimble/common/aarch64/compat.h`

**现象**：代码使用了 x86 的 `_pext_u64` (BMI2) 指令，ARM64 没有该指令。

**修复**：创建软件模拟文件：

```cpp
#pragma once

#include <cstdint>

// Software emulation of x86 BMI2 _pext_u64 for aarch64.
inline uint64_t _pext_u64(uint64_t data, uint64_t mask) {
  uint64_t result = 0;
  int bitPos = 0;
  while (mask != 0) {
    if (mask & 1) {
      result |= ((data & 1) << bitPos);
      ++bitPos;
    }
    data >>= 1;
    mask >>= 1;
  }
  return result;
}
```

然后在使用 `_pext_u64` 的源文件中对 ARM64 平台做条件引用。

---

### 9. `size_t` vs `uint64_t` 类型不匹配

**背景**：macOS ARM64 上 `size_t` = `unsigned long`，`uint64_t` = `unsigned long long`。二者位宽相同但类型不同，导致 `std::min` 等模板函数推导失败。

#### 9a. StreamData.h — StringBuffer::lengths 返回类型

**文件**：`dwio/nimble/velox/StreamData.h`

**修复**：将 `StringBuffer::lengths` 的返回类型从 `Vector<size_t>&` 改为 `Vector<uint64_t>&`（与成员变量 `lengths_` 的类型 `Vector<uint64_t>` 一致）。

#### 9b. StreamChunker.h — std::min 类型推导失败

**文件**：`dwio/nimble/velox/StreamChunker.h`（约第 285 行）

```cpp
// 修改前
const size_t nonNullsInChunk = std::min(maxChunkSize_, remainingNonNulls);

// 修改后
const size_t nonNullsInChunk =
    std::min(static_cast<size_t>(maxChunkSize_), remainingNonNulls);
```

#### 9c. ColumnLoader.h — std::min 类型推导失败

**文件**：`dwio/nimble/velox/selective/ColumnLoader.h`（约第 184 行）

```cpp
// 修改前
const auto childrenCount = std::min(
    rowVector->childrenSize(),
    static_cast<uint64_t>(localTypeWithId.size()));

// 修改后
const auto childrenCount = std::min(
    rowVector->childrenSize(),
    static_cast<size_t>(localTypeWithId.size()));
```

---

### 10. `std::shared_ptr::unique()` 在 C++20 中已移除

**文件**：`dwio/nimble/velox/selective/VariableLengthColumnReader.cpp`

**现象**：`no member named 'unique' in 'std::shared_ptr<...>'`

**修复**：将所有 `.unique()` 替换为 `.use_count() == 1`：

```bash
sed -i '' 's/\.unique()/\.use_count() == 1/g' dwio/nimble/velox/selective/VariableLengthColumnReader.cpp
```

---

### 11. `std::random_shuffle` 在 C++20 中已移除

**涉及文件**：
- `dwio/nimble/encodings/tests/StatisticsTest.cpp`
- `dwio/nimble/encodings/tests/NullableEncodingTest.cpp`
- `dwio/nimble/encodings/tests/BucketBenchmarks.cpp`
- `dwio/nimble/velox/tests/LayoutPlannerTest.cpp`

**修复**：
1. 添加 `#include <random>`
2. 将 `std::random_shuffle(begin, end)` 替换为 `std::shuffle(begin, end, std::mt19937{std::random_device{}()})`

---

### 12. macOS linker 不支持 `--gc-sections`

**文件**：`CMakeLists.txt`（项目根目录）

**现象**：`ld: unknown options: --gc-sections`

**修复**：

```cmake
# 修改前
add_link_options(-Wl,--gc-sections)

# 修改后
if(APPLE)
  add_link_options(-Wl,-dead_strip)
else()
  add_link_options(-Wl,--gc-sections)
endif()
```

---

### 13. `CppToType<long>` 在 ARM64 上无匹配

**文件**：`dwio/nimble/velox/tests/VeloxReaderTest.cpp`

**现象**：`no type named 'NativeType' in 'CppToType<long>'`。macOS ARM64 上 `long` ≠ `int64_t`（`long` = `long`, `int64_t` = `long long`），Velox 的 `CppToType` 没有为 `long` 注册特化。

**修复**：将测试代码中的模板参数 `<long>` 替换为 `<int64_t>`：

```bash
sed -i '' 's/flatVector<long>/flatVector<int64_t>/g; \
           s/arrayVector<long>/arrayVector<int64_t>/g; \
           s/mapVector<long, long>/mapVector<int64_t, int64_t>/g' \
    dwio/nimble/velox/tests/VeloxReaderTest.cpp
```

---

## 快速修复脚本

将以上所有修改整合后，可以编写一个一键修复脚本。核心步骤：

```bash
# 0. 前置
brew unlink apache-arrow 2>/dev/null || true

# 1. 清除旧缓存
rm -rf _build/debug/CMakeCache.txt

# 2. 应用补丁（建议将上述修改做成 .patch 文件）
# git apply macos_arm64.patch

# 3. 编译
make debug
```

---

## 修改文件汇总

| 文件 | 修改类型 | 问题编号 |
|------|----------|----------|
| `CMakeLists.txt` | 编辑 | #2, #3, #12 |
| `velox/CMake/resolve_dependency_modules/boost/CMakeLists.txt` | 编辑 | #1 |
| `velox/CMake/resolve_dependency_modules/arrow/CMakeLists.txt` | 编辑 | #4 |
| `velox/CMake/Findglog.cmake` | 编辑 | #5 |
| `velox/velox/common/base/Fs.cpp` | 编辑 | #6 |
| `velox/velox/common/process/ThreadDebugInfo.cpp` | 编辑 | #6 |
| `dwio/nimble/common/NimbleException.cpp` | 编辑 | #7 |
| `dwio/nimble/common/aarch64/compat.h` | 新建 | #8 |
| `dwio/nimble/velox/StreamData.h` | 编辑 | #9a |
| `dwio/nimble/velox/StreamChunker.h` | 编辑 | #9b |
| `dwio/nimble/velox/selective/ColumnLoader.h` | 编辑 | #9c |
| `dwio/nimble/velox/selective/VariableLengthColumnReader.cpp` | 编辑 | #10 |
| `dwio/nimble/encodings/tests/StatisticsTest.cpp` | 编辑 | #11 |
| `dwio/nimble/encodings/tests/NullableEncodingTest.cpp` | 编辑 | #11 |
| `dwio/nimble/encodings/tests/BucketBenchmarks.cpp` | 编辑 | #11 |
| `dwio/nimble/velox/tests/LayoutPlannerTest.cpp` | 编辑 | #11 |
| `dwio/nimble/velox/tests/VeloxReaderTest.cpp` | 编辑 | #13 |
