# simple agent

`simple agent` 是一个运行在 Windows 上的极简本地编程 agent。它通过任意
OpenAI 兼容的 Chat Completions 接口驱动模型，在指定工作目录内使用四个工具
完成「读取文件 → 修改文件 → 执行命令验证」的循环，并提供原生 GUI 和控制台
两种前端。

项目使用 C11 编写，界面直接基于 Win32，HTTPS 由 WinHTTP 完成，源码不引入
第三方库。编译产物是两个独立的 exe，带图标和清单；CLI 版本还包含内置自测。

---

## 特性

- **原生 Windows 界面**：Win32 控件 + RichEdit 对话区，无浏览器、无 Electron。
- **GUI / CLI 双前端**：两个程序共用同一套 agent 核心和工具实现。
- **四个工具**：`read` / `write` / `edit` / `exec`，覆盖日常代码修改与验证。
- **工作区约束**：文件工具只能访问工作区内的路径；`exec` 以工作区为初始目录。
- **任意兼容接口**：OpenAI、DeepSeek、Ollama、vLLM、自建网关等，只要支持
  OpenAI 风格的 `/chat/completions` 和 tool calling。
- **中英双语**：界面文字和模型回复语言可切换，选择写入 `.env`。
- **零第三方依赖**：只链接 Windows 自带的系统库；TLS 使用系统证书库，
  代理使用 WinHTTP 的系统配置。
- **单文件产物**：GUI 和 CLI 各自生成一个 exe，图标和 manifest 已嵌入；
  支持 DPI aware、long path aware 和 Common Controls v6。
- **内置自测**：覆盖 JSON、UTF-8、行拆分、工具、沙箱和命令执行。

---

## 快速开始

### 1. 构建

需要 Windows 10 及以上版本，以及下面任一工具链：

**MinGW-w64（MSYS2）**

```bash
make            # 生成 simple-agent.exe 和 simple-agent-cli.exe
make test       # 运行内置自测
make clean
```

**Visual Studio 2022（“使用 C++ 的桌面开发”）**

```bat
build.bat
```

`build.bat` 会通过 `vswhere` 自动查找 Visual Studio 并调用 `vcvars64.bat`；
也可以直接在 “x64 Native Tools Command Prompt” 中运行。资源文件（图标 +
manifest）由 `rc.exe` 编译。

产物：

| 文件 | 说明 |
| --- | --- |
| `simple-agent.exe` | GUI 版（windowed，不弹控制台） |
| `simple-agent-cli.exe` | 控制台版，便于脚本化和测试 |

`run.bat` 会在 `simple-agent.exe` 不存在时先尝试用 `make` / `mingw32-make`
构建，然后启动 GUI。

### 2. 配置

首次启动时如果还没有 API key，程序会自动打开「设置」窗口。填入 API key、
接口地址和模型名后保存即可；配置会写入 **exe 同目录的 `.env`**。

也可以手动复制模板：

```bat
copy .env.example .env
notepad .env
```

### 3. 运行

```bat
simple-agent.exe
simple-agent.exe --workspace D:\proj
```

在输入框中描述任务，按 `Enter` 发送，`Shift+Enter` 换行。开始前可以用
「工作目录…」选择 agent 可以操作的文件夹。

---

## 构建说明

### MinGW / MSYS2

```bash
make
```

Makefile 默认使用 `gcc` 和 `windres`，可通过变量覆盖：

```bash
make CC=clang WINDRES=windres
```

编译选项包含 `-std=c11 -Wall -Wextra -DUNICODE -D_UNICODE`，GUI 使用
`-mwindows -municode` 链接，因此不会弹出额外控制台。

### Visual Studio

```bat
build.bat
```

脚本会：

1. 优先使用当前环境中的 `cl.exe` / `rc.exe`；
2. 否则通过 `vswhere` 定位 Visual Studio；
3. 编译资源并链接 GUI 与控制台两个版本；
4. 删除中间 `.obj` 文件。

MSVC 默认使用动态 CRT，分发到没有安装 VC++ 运行库的机器时可能需要该运行库；
如需完全独立的 exe，可在 `build.bat` 的 `CFLAGS` 中加入 `/MT`。MinGW 构建则
只依赖 Windows 自带的系统 DLL。

### 资源

`res/app.rc` 把 `icon.ico` 和 `res/app.manifest` 嵌入可执行文件。manifest
启用 Common Controls v6、DPI aware 和 long path aware。`icon.png` 是图标源
文件，不参与构建。

---

## 运行与命令行参数

### GUI

```bat
simple-agent.exe
simple-agent.exe --workspace D:\proj
simple-agent.exe --help
```

- 默认工作目录是 **exe 所在目录**。
- `.env` 始终从 exe 同目录读取和写入。
- `--workspace DIR` 和 `--workspace=DIR` 两种写法都支持；它只改变工作区，
  不改变 `.env` 的位置。
- `--help` 会弹出一个简单的用法对话框。

### CLI

```bat
simple-agent-cli.exe
simple-agent-cli.exe --workspace D:\proj --env D:\proj\.env
simple-agent-cli.exe --selftest
simple-agent-cli.exe --help
```

- 默认工作目录是**当前目录**。
- 默认 `.env` 是 exe 同目录；`--env FILE` / `--env=FILE` 可以指定其他文件。
- 控制台输入输出统一使用 UTF-8。

CLI 命令：

| 命令 | 说明 |
| --- | --- |
| `/help` | 显示帮助 |
| `/clear` | 清空对话并重置上下文，工具沙箱保持不变 |
| `/workspace <dir>` | 切换工作目录并重置对话 |
| `/lang zh\|en` | 切换回复语言，并写入 `.env` |
| `/exit`、`/quit` | 退出 |

CLI 不提供设置窗口；API key 等配置来自环境变量或 `--env` 指定的文件。

---

## 配置

`.env` 使用简单的 `KEY=VALUE` 格式，支持空行、`#` 注释、值两侧的空白和
单/双引号，不支持 `export` 和多行值。**真实进程环境变量优先于 `.env`**。

| 变量 | 必填 | 默认值 | 说明 |
| --- | --- | --- | --- |
| `OPENAI_API_KEY` | 是 | – | Bearer token；为空时 GUI 会提示并自动打开设置 |
| `OPENAI_BASE_URL` | 否 | `https://api.openai.com/v1` | OpenAI 兼容接口根地址；末尾 `/` 会被忽略，实际请求 `{base}/chat/completions` |
| `AGENT_MODEL` | 否 | `gpt-4o-mini` | 模型名 |
| `UI_LANG` | 否 | `zh` | 界面语言；`en` 为英文，其他值按 `zh` 处理（大小写不敏感） |

设置窗口只有三项输入：API key、接口地址、模型名。API key 以圆点掩码显示，
窗口底部会显示 `.env` 的保存路径。保存时会同时写入当前语言，并把四项配置
更新到当前进程环境；下次启动时，真实环境变量仍然优先。

注意：

- `.env` 中的 API key 是明文保存的。`.gitignore` 已忽略 `.env`，不要把它
  提交到仓库或分享给他人。
- GUI 的 `--workspace` 不会改变 `.env` 位置；如果 exe 所在目录不可写，需要
  手动设置环境变量或调整目录权限。
- 接口必须支持 OpenAI 风格的 tool calling；仅支持普通对话的接口无法使用
  文件工具。
- 配置值过长时会被截断：API key 和接口地址最多 1 023 字节，模型名最多
  255 字节。

---

## 工具

所有工具调用都由模型发起，结果以文本形式返回给模型。参数必须是 JSON 对象，
出现未知参数会直接被拒绝；工具错误以 `error: ...` 文本返回，不会中断进程。

| 工具 | 参数 | 行为 |
| --- | --- | --- |
| `read` | `path`，`offset=1`，`limit=400` | 读取 UTF-8 文本，返回带行号的内容；非 UTF-8 文件直接拒绝 |
| `write` | `path`，`content` | 新建或整文件覆盖，自动创建父目录，不做换行转换 |
| `edit` | `path`，`old_text`，`new_text`，`replace_all=false` | 精确替换文本；0 次或多次（未开 `replace_all`）时拒绝 |
| `exec` | `command`，`timeout=120` | 在工作区中执行 `cmd.exe /c`，返回退出码、stdout 和 stderr |

### `read`

- `offset` 从 1 开始；超出文件行数时返回空范围提示。
- 输出带 `行号 + 两个空格` 前缀，并标明当前范围（如 `lines 1-2 of 100`）。
- 文件必须是合法 UTF-8；遇到非法字节会报告首次出现的位置。
- 单次工具输出上限为 20 000 字节，截断时不会切断 UTF-8 序列。

### `write`

- `content` 必须是字符串，按原始字节写入，不自动转换 `\n` / `\r\n`。
- 父目录不存在时会递归创建。
- 成功消息中的字符数按 Unicode 码点计算。

### `edit`

- `old_text` 必须非空，并且与文件内容逐字节匹配（包括空白）。
- 0 次匹配：返回 `error: old_text not found ...`。
- 多次匹配且未设置 `replace_all=true`：返回匹配次数并拒绝修改。
- `replace_all=true` 时替换所有非重叠匹配，并返回替换次数。
- 只读/写入 UTF-8 文件；非 UTF-8 文件会被拒绝。

### `exec`

- 命令通过 `cmd.exe /c` 执行，初始工作目录是工作区根目录。
- `timeout` 单位为秒，最小 1，默认 120；超时会终止该命令进程并返回错误。
- stdout 与 stderr 分别捕获；stderr 非空时以 `[stderr]` 分段附加。
- 输出以 `exit=<code>` 开头；没有任何输出时显示 `(no output)`。
- 子进程 stdout/stderr 先按 UTF-8 解码，失败时按系统 ANSI 代码页
  （中文 Windows 通常为 cp936）解码；换行统一为 `\n`。
- 子进程 stdin 连接到 `NUL`，不支持交互式命令。
- 输出同样受 20 000 字节上限限制。

### 路径与沙箱

`read` / `write` / `edit` 的路径可以是相对路径，也可以是绝对路径，但解析后
必须位于工作区内，否则返回：

```text
error: path escapes workspace: ...
```

路径会先规范化（处理 `.`、`..`、斜杠和大小写不敏感比较），再做前缀判断。
需要注意：这里只做词法路径判断，不解析符号链接、目录联接或其他重解析点。
因此不要在工作区内放置指向外部敏感目录的链接。

`exec` 只把工作区当作**初始目录**，并没有操作系统级文件隔离；命令本身仍
可以访问工作区外的文件。详见「安全与隐私」。

---

## 界面

GUI 从上到下由以下部分组成：

- **顶部栏**：当前模型名，以及「English / 中文」「工作目录…」「清空」
  「设置」按钮。
- **对话区**：RichEdit，只读；用户消息、助手回复、工具调用、工具结果和错误
  使用不同颜色/缩进显示。
- **等待提示行**：任务运行期间显示 `| / - \` 转圈字符和当前阶段，例如
  「正在执行 exec…」。
- **输入框**：多行文本，`Enter` 发送，`Shift+Enter` 换行。
- **发送 / 停止**：任务运行时「发送」禁用，「停止」启用。
- **状态栏**：显示当前阶段和已耗时秒数；空闲时显示「就绪」。

按钮行为：

| 按钮 | 行为 |
| --- | --- |
| **English / 中文** | 切换界面语言和模型回复语言；会重置当前对话并写入 `.env` |
| **工作目录…** | 选择工作区；切换后重置对话和工具沙箱 |
| **清空** | 清空对话并重置上下文，不改变工作区 |
| **设置** | 修改 API key、接口地址、模型名；保存到 `.env` |
| **发送** | 发送输入框内容；没有 API key 时会先打开设置 |
| **停止** | 请求停止当前任务 |

停止是协作式的：停止标志会在两次模型调用之间、以及每个工具调用之前检查。
**正在进行的 HTTP 请求不会被立即打断**，需要等请求返回后才会生效。任务运行
期间，工作区、语言、清空和发送按钮会被禁用。

窗口标题显示当前工作区路径。首次启动没有 API key 时，设置窗口会自动弹出。

---

## CLI 输出

CLI 与控制台交互，适合脚本化或在不方便开窗口的环境中使用：

```text
> 找出项目里的 TODO 并汇总

-> read  path=src/main.c, limit=400
...
```

- 助手文本、工具调用、工具结果都会打印到 stdout。
- 工具结果在控制台中最多显示 2 000 个字符，超出部分标记为
  `[…] truncated in console`；模型实际收到的是完整结果（仍受 20 000 字节
  上限限制）。
- 没有转圈动画；每次任务会等待完整的模型响应和工具执行结果。
- 网络错误、工具错误和无法写入 `.env` 等消息会以 `[error]` /
  `[warning]` 形式打印。

---

## 工作流程

一次用户输入的处理过程：

1. `config_load()` 读取 `.env` 和真实环境变量，得到 API key、接口地址、模型和语言。
2. `agent_new()` 创建 agent，初始化工作区沙箱，并写入系统提示词。
3. 用户消息被追加到内存中的消息历史。
4. 向 `{base_url}/chat/completions` 发送非流式 POST，请求体包含 `model`、
   `messages`、`tools` 和 `tool_choice: "auto"`。
5. 助手回复被追加到历史；如果包含 `tool_calls`，按顺序逐个执行工具，并把
   工具结果以 `role: "tool"` + `tool_call_id` 追加到历史，然后回到第 4 步。
6. 当助手不再调用工具时，本轮结束；如果达到 40 步上限仍未结束，返回最后的
   助手文本或 `(stopped after 40 steps)`。

其他行为：

- HTTP 超时为 300 秒；会跟随重定向；响应体超过 32 MB 时截断。
- 4xx/5xx 会显示 HTTP 状态码、请求 URL 和响应体前 1 000 个字符。
- 非流式请求：必须等完整响应返回，界面才会更新助手文本。
- 同一轮中的多个工具调用按顺序执行，不并行。
- 消息历史只保存在内存中；关闭程序、清空、切换语言或切换工作区都会丢失
  当前上下文。
- 没有自动上下文裁剪或摘要。长对话是否超限取决于接口和模型的上下文窗口，
  超限时通常表现为 HTTP 错误。
- 没有重试/退避机制；网络失败会直接结束当前轮。

GUI 中，一次任务在单独的 worker 线程中运行，通过 `WM_APP` 消息把事件发回
UI 线程；CLI 则直接使用同一个事件回调打印结果。

---

## 代码结构

```text
src/util.c       内存、StrBuf、UTF-8、行拆分、宽窄字符串、文件读写、路径规范化
src/json.c       小型 JSON DOM 解析与序列化（支持 \uXXXX 和代理对）
src/http.c       WinHTTP：POST JSON、状态码、错误信息、超时、重定向
src/tools.c      read / write / edit / exec，工作区沙箱，输出截断
src/config.c     .env 读写、环境变量覆盖、默认值
src/agent.c      提示词、工具 schema、消息历史、tool-calling 循环、事件回调
src/ui.c         Win32 GUI：RichEdit 对话区、worker 线程、事件队列、设置窗口
src/cli.c        控制台 REPL（复用同一套 agent 核心）
src/main_gui.c   GUI 入口（wWinMain）
src/main_cli.c   CLI / 自测入口（main）
src/selftest.c   内置自测（JSON / UTF-8 / 行拆分 / 工具 / 沙箱 / exec）
res/app.rc       图标 + manifest
res/app.manifest Common Controls v6、DPI aware、long path aware
icon.ico         嵌入 exe 的应用图标
icon.png         图标源文件
Makefile         MinGW / MSYS2 构建
build.bat        MSVC 构建
run.bat          按需构建并启动 GUI
.env.example     配置模板
```

内部字符串统一使用 UTF-8；只有在调用 Win32 API 时才转换为宽字符。`read`
和 `edit` 会拒绝非 UTF-8 文本，避免在编辑时破坏未知编码的内容。

---

## 扩展

### 添加一个工具

1. 在 `src/agent.c` 的 `TOOLS_JSON` 中加入对应的 JSON Schema。
2. 在 `src/tools.c` 中实现处理函数，用 `check_args()` 校验允许的参数。
3. 在 `tools_call()` 中按工具名分派。
4. 在 `src/selftest.c` 中补充测试（正常路径、错误参数、沙箱边界）。
5. 界面代码无需修改；工具调用和结果会自动通过事件回调显示。

工具失败时应返回以 `error: ` 开头的字符串，而不是让进程崩溃或退出。

### 添加界面文案

在 `src/ui.c` 顶部：

- 在 `T_*` 枚举中加入键；
- 在 `ZH[]` 和 `EN[]` 两个数组中同时提供文本；
- 在 `retranslate()` 中更新对应控件。

两个数组的长度必须与 `T_COUNT` 一致。

### 测试

```bash
make test
# 或
simple-agent-cli.exe --selftest
```

自测会：

- 在系统临时目录创建独立目录；
- 检查 JSON 解析/序列化、UTF-8 处理、行拆分；
- 检查工具的正常路径、错误参数、沙箱逃逸、非 UTF-8 文件；
- 检查 `exec` 的退出码、stderr、超时和代码页解码；
- 结束后删除临时文件。

自测不会访问网络，也不会创建 GUI 窗口。

---

## 已知限制

- 仅支持 Windows 10 及以上版本；依赖 Win32、RichEdit 和 WinHTTP。
- 仅支持非流式响应，长回答需要等待完整返回。
- 「停止」不会中断正在进行的 HTTP 请求。
- 没有 token/费用统计、上下文压缩、自动重试或多会话管理。
- 消息历史和界面内容不会持久化，退出即丢失。
- 只处理 UTF-8 文本；二进制文件不能 `read` / `edit`。
- 工具输出上限 20 000 字节；GUI/CLI 显示另有 2 000 字符的截断。
- 单轮最多 40 步。
- 没有工具执行确认；`exec` 会直接运行模型给出的命令。
- 文件工具是路径级沙箱，不是操作系统级隔离；`exec` 可以访问工作区外内容。
- 不解析符号链接/目录联接，工作区内指向外部的链接可能绕过路径检查。
- 不支持多模态输入、图片或附件。

---

## 安全与隐私

`exec` 会直接执行模型生成的 shell 命令，**没有确认步骤**。请只在信任的目录
中运行，并遵守以下建议：

- 不要在包含重要文件、生产配置或长期密钥的目录中让 agent 自由操作。
- 使用最低权限账户运行；不要以管理员身份启动。
- 执行前检查模型准备运行的命令，尤其是删除、覆盖、上传和网络相关操作。
- 模型请求、你输入的内容、工具读取的文件内容以及命令输出都会发送到你配置
  的接口服务商；不要在处理敏感数据的目录中运行。
- API key 明文保存在 `.env` 中；不要提交、截图或分享该文件。
- 优先使用 `https://` 接口；HTTP 接口的请求和响应没有传输加密。
- 文件工具的沙箱只覆盖 `read` / `write` / `edit` 的路径解析。`exec` 以工作区
  为初始目录，但命令本身仍拥有当前用户的文件系统权限。
- 不要在工作区内放置指向外部目录的符号链接、目录联接或其他重解析点。

---

## 常见问题

**启动后提示没有 API key / 设置窗口反复弹出**

确认 `.env` 位于 exe 同目录，且 `OPENAI_API_KEY` 非空。GUI 不接受 `--env`；
CLI 可以用 `--env FILE` 指定其他位置。也可以直接设置进程环境变量，环境变量
优先于 `.env`。

**设置保存失败**

exe 所在目录可能不可写。把程序放到有写权限的目录，或手动创建 `.env` /
设置环境变量。CLI 的 `/lang` 也会尝试写入 `.env`，失败时会打印警告。

**返回 401 / 403**

API key 无效、过期或没有该模型的权限。检查 `OPENAI_API_KEY` 和接口服务商
的要求。

**返回 404 或 “unexpected response”**

检查 `OPENAI_BASE_URL`。程序会请求 `{base_url}/chat/completions`，因此 base
URL 不应包含 `/chat/completions`。确认接口兼容 OpenAI Chat Completions，并且
支持 tools / tool calling。

**返回 400 / 上下文过长**

对话历史没有自动裁剪。使用「清空」开始新对话，或减少单次读取的文件范围。

**`error: path escapes workspace`**

路径解析后不在工作区内。使用相对路径，或通过「工作目录…」切换到包含目标
文件的目录。绝对路径只有在工作区内时才允许。

**`error: old_text not found` 或 `appears N times`**

`edit` 要求逐字节匹配。检查空格、缩进和换行；如果同一段文本出现多次，
补充上下文使其唯一，或显式传入 `replace_all=true`。

**`exec` 输出乱码**

程序优先按 UTF-8 解码子进程输出，失败时按系统 ANSI 代码页解码。让命令输出
UTF-8 通常最可靠；二进制输出不适合通过 `exec` 查看。

**构建失败**

- MinGW：确认 `gcc`、`windres` 和 `make` / `mingw32-make` 在 `PATH` 中。
- MSVC：安装 Visual Studio 的「使用 C++ 的桌面开发」工作负载，或直接在
  x64 Native Tools 命令提示符中运行 `build.bat`。
- 链接或覆盖失败：先关闭正在运行的 `simple-agent.exe`。

**GUI 启动失败**

程序需要 Windows 10+ 和 `Msftedit.dll`。确认使用的是 windowed 版本
`simple-agent.exe`，而不是控制台版本；也可以先用
`simple-agent-cli.exe --selftest` 检查基础功能。

