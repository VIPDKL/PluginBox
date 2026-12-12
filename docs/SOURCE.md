# 插件源格式说明

本文说明 PluginBox 支持的四种插件源、各自的接口约定、自定义源（pb）的 JSON 字段，
以及添加自定义源时容易踩到的问题。实现代码见 `src/app/app_sources.c`。

## 一、总览

| 类型 | 识别方式 | 列表接口 | 下载直链来源 |
| --- | --- | --- | --- |
| pb | URL 中不含其它平台关键字 | 源地址本身 | 条目自带 download 字段 |
| modrinth | URL 含 `modrinth.com` | `/v2/search` | 批量版本接口 |
| hangar | URL 含 `hangar.papermc.io` | `/api/v1/projects` | 项目版本接口 |
| github | URL 含 `api.github.com` | `/search/repositories` | `releases/latest` |

类型判定由 `app_source_kind()` 完成，返回值 0/1/2/3 依次对应 pb/modrinth/hangar/github。
判定只做 URL 关键字匹配，因此自定义源地址里不要出现这三个域名，否则会被当成对应平台解析。

拉取流程：

1. `app_fetch_all_sources()` 先把代次（generation）+1，清空市场列表，然后给每个启用的源起一个后台线程；
2. 线程里调用 `source_fetch(idx)`，进入函数时记录当前代次；
3. `source_fetch` 取列表、解析、逐条用 `app_plugin_add()` 追加到市场列表（内部加锁，线程安全）；
4. 结束时调用 `app_source_finish(idx, ok, msg)` 更新该源的状态与提示；
5. 代次在拉取过程中发生变化，说明主线程已经开始了新一轮拉取，本次结果整体丢弃，也不改源状态，
   返回值 -1。

`source_fetch` 是阻塞调用，只能在后台线程里用，不要在界面线程直接调用。

## 二、通用约定

- 只接受 `http://` 与 `https://` 源地址，其它形式直接标记失败并提示“仅支持 http/https 源地址”。
- 统一请求头：`Accept: application/json`，UA 为
  `PluginBox/1.0.0 (https://github.com/VIPDKL/PluginBox)`。GitHub 额外使用
  `Accept: application/vnd.github+json`。Modrinth 官方要求 UA 能识别调用方，不要改成空 UA。
- 超时由 HTTP 层控制（连接 15s、发送 30s、接收 60s），单次响应体上限 32MB。
- 摘要统一截断到 200 字节，并且保证落在 UTF-8 字符边界上。
- 所有条目落库时 `state = 0`、`inst_ver` 为空、`src` 为源下标。
- 单个源一次最多处理 200 条，超出的部分丢弃，避免异常响应吃满内存。
- 分类统一映射成中文：工具、管理、经济、玩法、世界、保护、聊天、传送、其他。
  加载器标签（paper、spigot、fabric、purpur 等）不参与分类。

`Plugin` 结构各字段容量：id 128、name 160、author 80、version 40、desc 600（实际只用 200）、
dl 900、page 300、category 48、file_name 160。

## 三、pb 自定义源

源地址返回的 JSON 可以是对象（`plugins` 数组）也可以是直接数组：

```json
{
    "name": "我的源",
    "version": "1",
    "plugins": [
        {
            "id": "demo",
            "name": "演示插件",
            "author": "tester",
            "version": "1.0",
            "description": "插件简介",
            "category": "工具",
            "download": "https://example.com/demo.jar",
            "filename": "demo.jar",
            "size": 102400,
            "page": "https://example.com/demo",
            "kind": "java"
        }
    ]
}
```

`name`、`version` 属于源的元信息，当前只做兼容，不参与列表展示。

字段表：

| 字段 | 别名 | 类型 | 必填 | 说明 |
| --- | --- | --- | --- | --- |
| id | 无 | 字符串 | 建议 | 唯一标识；缺失时退回 name |
| name | 无 | 字符串 | 建议 | 显示名称；缺失时退回文件名或 id |
| author | 无 | 字符串 | 否 | 作者 |
| version | 无 | 字符串 | 否 | 版本号 |
| description | desc | 字符串 | 否 | 简介，超过 200 字节按 UTF-8 截断 |
| category | 无 | 字符串 | 否 | 分类，命中映射表时转中文，中文原值保留 |
| download | dl | 字符串 | 是 | 下载直链，必须 http/https 绝对地址 |
| filename | file | 字符串 | 否 | 文件名，缺失时从 download 的路径部分推断并去掉查询串 |
| size | 无 | 数字/字符串 | 否 | 字节数；字符串形式也接受 |
| page | 无 | 字符串 | 否 | 项目主页 |
| kind | 无 | 字符串 | 否 | `java` / `bedrock`，仅在 category 缺失时用于分类 |

规则：

- `download`、`description`、`filename` 优先取第一个字段，为空时再取别名。
- 以 `./` 或 `/` 开头的相对地址无法下载，整条跳过并写日志；非 http/https 的地址同样跳过。
- `kind` 为 `java` 时分类填“Java版”，`bedrock` 时填“基岩版”，未写 kind 且没有 category 时填“其他”。
- `download` 为空是允许的：条目会出现在市场里，但安装时会因为缺少直链失败，建议提供绝对地址。

## 四、Modrinth

列表接口（`limit` 建议 100，`facets` 用来限定只取插件）：

```
https://api.modrinth.com/v2/search?limit=100&facets=[["project_type:plugin"],["categories:paper"]]
```

注意 facets 里的 `[`、`]`、`"` 必须做 URL 编码（例如 `%5B%22project_type:plugin%22%5D`），
直接照抄未编码的地址会被服务端以 400 拒绝。

响应 `{"hits":[{...}], "offset":0, "limit":100, "total_hits":...}`，用到的字段：

| 响应字段 | 用途 |
| --- | --- |
| project_id | 插件 id，`source_resolve` 用它查版本 |
| slug | 主页地址 `https://modrinth.com/plugin/{slug}` |
| title | 名称 |
| author | 作者 |
| description | 简介 |
| categories / display_categories | 分类，优先 display_categories，跳过加载器标签 |
| latest_version | 版本 id，不是版本号，用于批量版本接口 |

版本号与直链要再请求一次批量接口：

```
https://api.modrinth.com/v2/versions?ids=["<版本id1>","<版本id2>",...]
```

`ids` 是 JSON 数组再做 URL 编码。

**批量版本接口必须传 latest_version 的版本 id，传 project_id 会返回空数组**（实测传 project_id
得到 `[]`，看起来像接口坏了，其实是 id 类型不对）。每批最多 100 个 id，超过要分批。

批量响应是数组，每项 `{"id","version_number","files":[{"url","filename","size","primary"}]}`：

- `version_number` 填 version；
- 优先取 `primary` 为真的文件，没有就取第一个；
- `url`、`filename`、`size` 填 dl、file_name、size；
- 用响应里的 `id` 与列表里的 `latest_version` 对应，不要依赖返回顺序。

批量请求失败时降级：version 填 `latest`，dl 留空，安装前由 `source_resolve` 再补。
`source_resolve` 请求 `/v2/project/{project_id}/version`，version 字段不等于 `latest` 时
优先挑 `version_number` 相同的那一项，挑不到再用第一项。

同一个版本号常常同时存在 fabric、neoforge、paper 等多个文件，因此挑选时再按 `loaders`
做一次过滤：优先 `paper`/`spigot`/`bukkit`/`purpur`/`folia`/`velocity`/`waterfall`/`bungeecord`
这类服务端加载器，避免给 Paper 服务器装上 neoforge 的包。实测同一项目 2.14.1 版本有
neoforge 与 paper 两个文件，按此规则会选 `veinminer-paper-2.14.1.jar`。

## 五、Hangar

列表接口：

```
https://hangar.papermc.io/api/v1/projects?limit=50&offset=0&platform=PAPER
```

响应 `{"pagination":{...},"result":[{...}]}`，用到的字段：
`name`、`namespace.owner`、`namespace.slug`、`description`、`category`、
`lastUpdated`、`avatarUrl`、`stats.downloads`。

- id 用 `owner/slug`；
- page 用 `https://hangar.papermc.io/{owner}/{slug}`；
- 分类取 `category`（取值如 `admin_tools`、`chat`、`economy`、`gameplay`、`world_management`）；
- 平台名从源地址的 `platform=` 参数读取，缺省为 `PAPER`。

版本接口：

```
https://hangar.papermc.io/api/v1/projects/{owner}/{slug}/versions?limit=5&platform=PAPER
```

响应 `{"result":[{"name","downloads":{"PAPER":{"fileInfo":{"name","sizeBytes"},"downloadUrl","externalUrl"}}}]}`：

- 版本号取 `name`；
- 直链取 `downloads.<平台>.downloadUrl`，文件名与大小取 `fileInfo.name` / `fileInfo.sizeBytes`；
- `downloadUrl` 可能为 `null`，此时只有 `externalUrl`，通常指向 Modrinth 的网页而不是文件，
  不能当直链，跳过该版本；
- owner/slug 大小写必须与 API 返回的一致，写错会得到
  `404 Unknown value 'xxx' for path variable 'slugOrId'`；
- `/latestrelease` 端点只返回一行纯文本版本号（`text/plain`），带 `Accept: application/json`
  还会 406，拿不到下载地址，因此不使用。

为了速度，搜索阶段只对前 12 个项目查版本，其余 version 填 `latest`、dl 留空，
安装前由 `source_resolve` 补齐。

## 六、GitHub（基岩版 PocketMine 生态）

列表接口：

```
https://api.github.com/search/repositories?q=topic:pocketmine-plugin&sort=stars&per_page=30
```

响应 `{"total_count":..., "items":[{...}]}`，用到的字段：
`full_name`、`name`、`description`、`owner.login`、`html_url`、`stargazers_count`、`releases_url`。

- id 用 `full_name`，author 用 `owner.login`，page 用 `html_url`；
- 分类固定为“基岩版”，file_name 默认 `{name}.phar`；
- 搜索阶段 dl 一律留空，避免每个仓库一次 release 请求把匿名配额打满。

直链在 `source_resolve` 里补：

```
https://api.github.com/repos/{full_name}/releases/latest
```

在 `assets` 里找第一个 `.phar`，没有就找第一个 `.zip`，取其 `browser_download_url`、`name`、`size`。
没有 release（404）或没有匹配资产时返回失败。

匿名接口每小时 60 次，403/429 时提示“GitHub 限流，稍后再试”。仓库没有发布 release 时
（例如只有源码的库）会一直补链失败，属于正常情况。

## 七、添加自定义源

1. 起一个能被访问到的 HTTPS 地址，返回本文第三节格式的 JSON；
2. 打开“插件源”页面，新增一条源，填名称与地址；
3. 保存后触发刷新，看到条目数与状态即可；
4. 自建源地址里不要包含 `modrinth.com`、`hangar.papermc.io`、`api.github.com`；
5. 用 HTTPS，避免明文与中间人改写。

最小可用示例：

```json
[
    {
        "id": "hello",
        "name": "HelloPlugin",
        "version": "1.0.0",
        "download": "https://example.com/HelloPlugin-1.0.0.jar",
        "filename": "HelloPlugin-1.0.0.jar",
        "size": 20480,
        "category": "工具"
    }
]
```

## 八、注意事项

- 下载直链必须是能直接返回文件的绝对地址；网页地址、网盘分享页、相对路径都会导致安装失败。
- `dl` 为空的条目依赖 `source_resolve` 二次请求，离线或限流时会补链失败，界面上应给出可重试的提示。
- 解析全过程都用 `json.h` 的接口并判空，字段类型不作假设：数字字段可能给成字符串，缺失字段
  一律按空值处理，不允许因为没有某个字段就跳过整个源。
- 网络错误、HTTP 非 2xx、JSON 解析失败都写 `pb_log`，并体现在源状态的 `msg` 里。
- 代次失效时不要写 `app_source_finish`，否则会把新一轮拉取刚设置的状态覆盖掉。
- 新增源类型时同步修改 `app_source_kind()`、`source_fetch()`、`source_resolve()` 与本文档。
