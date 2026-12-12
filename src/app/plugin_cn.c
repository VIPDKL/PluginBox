/* 常见插件中文名对照，内置开源社区译名 */
#include "common.h"
#include "app.h"
#include <ctype.h>

typedef struct {
    const char* key;
    const char* cn;
} CnName;

static const CnName k_names[] = {
    { "essentialsx", "基础指令套件" },
    { "essentials", "基础指令" },
    { "luckperms", "权限管理" },
    { "vault", "经济接口" },
    { "viaversion", "跨版本兼容" },
    { "viabackwards", "旧版本兼容" },
    { "placeholderapi", "占位符变量" },
    { "worldedit", "世界编辑" },
    { "worldguard", "区域保护" },
    { "coreprotect", "方块保护" },
    { "chunky", "区块预生成" },
    { "dynmap", "网页地图" },
    { "geyser", "基岩互通" },
    { "floodgate", "基岩免登录" },
    { "citizens", "NPC 系统" },
    { "mythicmobs", "自定义怪物" },
    { "shopguiplus", "商店界面" },
    { "auctionhouse", "拍卖行" },
    { "jobs", "职业系统" },
    { "mcmmo", "技能系统" },
    { "towny", "城镇系统" },
    { "factions", "阵营战争" },
    { "griefprevention", "领地保护" },
    { "multiverse", "多世界" },
    { "protocollib", "协议库" },
    { "tab", "玩家列表" },
    { "discordsrv", "Discord 互通" },
    { "clearlag", "实体清理" },
    { "skinsrestorer", "皮肤恢复" },
    { "prism", "方块日志" },
    { "chestshop", "箱子商店" },
    { "quickshop", "快速商店" },
    { "leaderheads", "排行榜" },
    { "votifier", "投票奖励" },
    { "crazycrates", "抽奖箱" },
    { "bedwars", "起床战争" },
    { "skywars", "空岛战争" },
    { "holographicdisplays", "全息文字" },
    { "decentholograms", "全息文字" },
    { "nocheatplus", "反作弊" },
    { "spark", "性能分析" },
    { "plan", "数据统计" },
    { "litebans", "封禁管理" },
    { "cmi", "综合管理" },
    { "deluxemenus", "菜单界面" },
    { "itemsadder", "自定义物品" },
    { "oraxen", "自定义物品" },
    { "mythicdrops", "掉落物" },
    { "papi", "变量接口" },
    { "skript", "脚本系统" },
    { "fastasyncworldedit", "异步世界编辑" },
    { "worldborder", "世界边界" },
    { "crackshot", "枪械" },
    { "griefdefender", "领地保护" },
    { "redprotect", "领地保护" },
    { "askyblock", "空岛生存" },
    { "bentobox", "空岛地牢" },
    { "superiorskyblock", "超级空岛" },
    { "iridiumskyblock", "空岛" },
    { "kits", "礼包" },
    { "vault", "经济接口" }
};

static void lower_copy(const char* in, char* out, int cap)
{
    int i;
    if (!out || cap <= 0) return;
    for (i = 0; in && in[i] && i < cap - 1; i++) {
        unsigned char c = (unsigned char)in[i];
        out[i] = (char)((c >= 'A' && c <= 'Z') ? c - 'A' + 'a' : c);
    }
    out[i] = 0;
}

const char* app_plugin_cn(const char* name)
{
    char key[128];
    int i;
    int n;
    if (!name || !name[0]) return NULL;
    lower_copy(name, key, sizeof(key));
    n = (int)(sizeof(k_names) / sizeof(k_names[0]));
    for (i = 0; i < n; i++) {
        if (strcmp(key, k_names[i].key) == 0) return k_names[i].cn;
    }
    for (i = 0; i < n; i++) {
        size_t len = strlen(k_names[i].key);
        if (strncmp(key, k_names[i].key, len) == 0 && (key[len] == 0 || key[len] == '-' ||
                                                       key[len] == '_' || key[len] == ' ')) {
            return k_names[i].cn;
        }
    }
    return NULL;
}
