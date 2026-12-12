/* 语言表实现：中文为键，英文为映射 */
#include "i18n.h"
#include "common.h"
#include "str.h"

static int g_lang = 0;

const char* i18n_label(int lang)
{
    return lang == 1 ? "English" : "简体中文";
}

void i18n_set(int lang)
{
    g_lang = (lang == 1) ? 1 : 0;
}

int i18n_lang(void)
{
    return g_lang;
}

typedef struct {
    const char* zh;
    const char* en;
} LangPair;

static const LangPair g_en[] = {
    { "插件盒子", "PluginBox" },
    { "市场", "Market" },
    { "已安装", "Installed" },
    { "服务器", "Servers" },
    { "源", "Sources" },
    { "设置", "Settings" },
    { "搜索插件", "Search plugins" },
    { "全部", "All" },
    { "下载", "Download" },
    { "加入购物车", "Add to cart" },
    { "购物车", "Cart" },
    { "安装", "Install" },
    { "安装中", "Installing" },
    { "安装完成", "Installed" },
    { "安装失败", "Install failed" },
    { "已安装插件", "Installed plugins" },
    { "检查更新", "Check updates" },
    { "一键更新", "Update all" },
    { "更新", "Update" },
    { "可更新", "Update available" },
    { "最新", "Up to date" },
    { "卸载", "Remove" },
    { "打开目录", "Open folder" },
    { "添加服务器", "Add server" },
    { "添加目录", "Add folder" },
    { "设为默认", "Set default" },
    { "默认", "Default" },
    { "删除", "Delete" },
    { "取消", "Cancel" },
    { "确定", "OK" },
    { "保存", "Save" },
    { "关闭", "Close" },
    { "返回", "Back" },
    { "同意并继续", "Agree and continue" },
    { "不同意", "Decline" },
    { "用户声明", "User notice" },
    { "我已知晓", "I understand" },
    { "选择插件目录", "Select plugin folder" },
    { "插件目录", "Plugin folder" },
    { "服务器目录", "Server folder" },
    { "服务器名称", "Server name" },
    { "Java 版", "Java" },
    { "基岩版", "Bedrock" },
    { "版本", "Version" },
    { "作者", "Author" },
    { "大小", "Size" },
    { "分类", "Category" },
    { "来源", "Source" },
    { "暂无插件", "No plugins" },
    { "加载中", "Loading" },
    { "加载失败", "Load failed" },
    { "重试", "Retry" },
    { "刷新", "Refresh" },
    { "全部源", "All sources" },
    { "启用", "Enabled" },
    { "禁用", "Disabled" },
    { "添加源", "Add source" },
    { "导入源", "Import source" },
    { "源地址", "Source URL" },
    { "源名称", "Source name" },
    { "内置", "Built-in" },
    { "主题", "Theme" },
    { "语言", "Language" },
    { "外观", "Appearance" },
    { "自定义", "Custom" },
    { "圆角", "Corner radius" },
    { "字体缩放", "Font scale" },
    { "主色", "Accent color" },
    { "深色", "Dark" },
    { "浅色", "Light" },
    { "恢复默认", "Reset" },
    { "关于", "About" },
    { "开源协议", "License" },
    { "检查到新版本", "New version found" },
    { "已是最新版本", "Already up to date" },
    { "正在检查更新", "Checking updates" },
    { "下载中", "Downloading" },
    { "取消下载", "Cancel" },
    { "选择服务器", "Choose server" },
    { "请选择要安装到的服务器", "Choose a server to install into" },
    { "没有可用服务器", "No server available" },
    { "请先添加服务器目录", "Add a server folder first" },
    { "已加入购物车", "Added to cart" },
    { "购物车为空", "Cart is empty" },
    { "清空", "Clear" },
    { "共", "Total" },
    { "项", "items" },
    { "确认", "Confirm" },
    { "提示", "Notice" },
    { "声明正文占位", "Notice body placeholder" },
    { "插件详情", "Plugin details" },
    { "打开项目主页", "Open project page" },
    { "复制下载地址", "Copy download URL" },
    { "已复制", "Copied" },
    { "失败", "Failed" },
    { "成功", "Done" },
    { "网络错误", "Network error" },
    { "文件错误", "File error" },
    { "没有匹配的插件", "No matching plugins" },
    { "搜索", "Search" },
    { "排序", "Sort" },
    { "默认排序", "Default" },
    { "按名称", "By name" },
    { "按下载量", "By downloads" },
    { "按更新时间", "By updated" },
    { "只看已安装", "Installed only" },
    { "个插件", "plugins" },
    { "个服务器", "servers" },
    { "个源", "sources" },
    { "缓存", "Cache" },
    { "清空缓存", "Clear cache" },
    { "配置文件", "Config file" },
    { "打开配置目录", "Open config folder" },
    { "重置全部数据", "Reset all data" },
    { "重置不可恢复", "Reset is irreversible" },
    { "作者信息", "Author" },
    { "协议说明", "License terms" },
    { "允许商用", "Commercial use allowed" },
    { "允许修改", "Modification allowed" },
    { "必须保留作者名", "Author credit required" },
    { "MIT 协议", "MIT License" },
    { "Material", "Material" },
    { "Miuix", "Miuix" },
    { "下载失败", "Download failed" },
    { "个", "" },
    { "仓库", "Repository" },
    { "允许商用、修改与分发", "Commercial use, modification and redistribution allowed" },
    { "再次点击确认重置，全部设置会丢失", "Click again to confirm reset, all settings will be lost" },
    { "写入插件目录失败", "Failed to write plugin folder" },
    { "准备中", "Preparing" },
    { "发现可更新插件", "Updates found" },
    { "可留空，自动命名", "Optional, auto named" },
    { "安装队列已满，请稍后", "Install queue full, try later" },
    { "已删除源", "Source removed" },
    { "已加载", "Loaded" },
    { "已取消", "Cancelled" },
    { "已安装优先", "Installed first" },
    { "已开始批量安装", "Batch install started" },
    { "已添加服务器", "Server added" },
    { "已添加源并开始加载", "Source added, loading" },
    { "已移除服务器目录", "Server folder removed" },
    { "已设为默认目录", "Set as default folder" },
    { "已重新扫描插件目录", "Plugin folders rescanned" },
    { "已重置全部数据", "All data reset" },
    { "开关控制是否参与拉取，自定义源可删除", "Toggle to include in fetch; custom sources can be deleted" },
    { "必须保留作者名与协议原文", "Author credit and license text must be kept" },
    { "我已阅读并同意上述声明", "I have read and agree to the notice" },
    { "拉取失败", "Fetch failed" },
    { "数据", "Data" },
    { "无法启动安装线程", "Cannot start install thread" },
    { "无法获取下载地址", "Cannot resolve download URL" },
    { "暂无描述", "No description" },
    { "服务器数量已达上限", "Server limit reached" },
    { "未启用", "Disabled" },
    { "未知作者", "Unknown author" },
    { "未知版本", "Unknown version" },
    { "正在安装", "Installing" },
    { "正在更新插件", "Updating plugins" },
    { "正在解析下载地址", "Resolving download URL" },
    { "没有可更新的插件", "No plugins to update" },
    { "没有找到 plugins 目录，请选择服务器根目录或插件目录", "No plugins folder found, choose the server root or plugins folder" },
    { "添加失败", "Add failed" },
    { "添加服务器根目录或 plugins 目录，自动识别插件位置", "Add a server root or plugins folder, detected automatically" },
    { "源地址需以 http 开头", "Source URL must start with http" },
    { "源地址需以 http 开头，添加后立即拉取", "URL must start with http; fetched right after adding" },
    { "源数量已达上限", "Source limit reached" },
    { "目录", "Folder" },
    { "等待加载", "Waiting" },
    { "缓存已清空", "Cache cleared" },
    { "自定义源", "Custom source" },
    { "解压失败", "Extract failed" },
    { "该目录已添加", "Folder already added" },
    { "请检查插件源或点击刷新", "Check your sources or refresh" },
    { "还没有可用的源", "No sources yet" },
    { "还没有扫描到已安装插件", "No installed plugins found" },
    { "还没有添加服务器目录", "No server folder added" },
    { "选择服务器目录", "Select server folder" },
    { "重新扫描", "Rescan" },
    { "重置需要连续点击两次确认", "Reset requires two clicks" },
};

const char* tr(const char* key)
{
    int i;
    if (!key) return "";
    if (g_lang == 0) return key;
    for (i = 0; i < (int)(sizeof(g_en) / sizeof(g_en[0])); i++) {
        if (strcmp(g_en[i].zh, key) == 0) return g_en[i].en;
    }
    return key;
}

void i18n_refresh(void)
{
}
