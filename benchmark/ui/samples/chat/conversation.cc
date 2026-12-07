/**
 * @file conversation.cc
 * @brief Provides fictional local conversations for the sample.
 */

#include "conversation.h"

namespace XOS::UI::Sample {

/**
 * @brief Seed the chat with illustrative everyday conversations.
 * @return Owned fictional conversations.
 */
std::vector<Conversation> CreateConversations() {
    return {
        {
         .title_   = "周末徒步计划",
         .avatar_  = "山",
         .color_   = "#D1E4D8",
         .members_ = {"林舟", "夏禾", "顾川", "陈一诺"},
         .messages_ =
                {
                    {"顾川", "顾", "#DAE6F0", "09:28", "周末的天气看起来不错。"},
                    {"林舟", "舟", "#CBDDD5", "09:32", "能早点出发吗？", {}, true},
                    {"夏禾", "夏", "#F4DBCC", "09:35", "可以，坐地铁一起过去。"},
                    {"夏禾",
                     "夏",
                     "#F4DBCC",
                     "09:41",
                     "周六走海岸线吧，从地铁口沿栈道走到灯塔，全程大约六公里。"},
                    {"顾川",
                     "顾",
                     "#DAE6F0",
                     "09:43",
                     "上周拍的栈道，早一点到刚好有顺光。",
                     "coast.jpg"},
                    {"陈一诺", "诺", "#F0D8CC", "09:44", "我把集合地点发到群里了。"},
                    {"林舟",
                     "舟",
                     "#CBDDD5",
                     "09:45",
                     "好啊，我带相机。九点在地铁口碰头！",
                     {},
                     true},
                }, },
        {
         .title_   = "陈一诺",
         .avatar_  = "诺",
         .color_   = "#F0D8CC",
         .members_ = {"林舟", "陈一诺"},
         .messages_ =
                {
                    {"林舟", "舟", "#CBDDD5", "09:28", "下午去门口新开的咖啡店吗？", {}, true},
                    {"陈一诺", "诺", "#F0D8CC", "09:38", "可以，三点见。我想试试他们的桂花拿铁。"},
                }, .unread_ = 1,
         },
        {
         .title_   = "产品设计组",
         .avatar_  = "设",
         .color_   = "#E3DEF0",
         .members_ = {"林舟", "陈一诺", "许知远"},
         .messages_ =
                {
                    {"陈一诺",
                     "诺",
                     "#F0D8CC",
                     "09:21",
                     "首页交互已经补进原型了，下午评审时我们一起过一遍。"},
                    {"许知远", "远", "#D9E8F1", "09:24", "入口图标的两种方案也整理好了。"},
                }, .unread_ = 2,
         },
        {
         .title_   = "家人",
         .avatar_  = "家",
         .color_   = "#F1E2C9",
         .members_ = {"林舟", "妈妈", "爸爸"},
         .messages_ =
                {{"妈妈", "妈", "#F1E2C9", "08:51", "晚上回来吃饭吗？煮了你爱喝的玉米汤。"}},
         },
        {
         .title_    = "许知远",
         .avatar_   = "远",
         .color_    = "#D9E8F1",
         .members_  = {"林舟", "许知远"},
         .messages_ = {{"许知远", "远", "#D9E8F1", "昨天", "上次那家二手书店的地址发我一下？"}},
         },
        {
         .title_   = "读书会",
         .avatar_  = "书",
         .color_   = "#E1E5D2",
         .members_ = {"林舟", "夏禾", "许知远"},
         .messages_ =
                {{"夏禾", "夏", "#F4DBCC", "昨天", "本周读到第三章，周日还是在老地方见。"}},
         .unread_ = 3,
         },
        {
         .title_    = "城市漫游",
         .avatar_   = "城",
         .color_    = "#DCE7E0",
         .members_  = {"林舟", "顾川"},
         .messages_ = {{"顾川", "顾", "#DAE6F0", "周二", "把本月的展览都标到地图上了。"}},
         },
        {
         .title_    = "夏禾",
         .avatar_   = "夏",
         .color_    = "#F4DBCC",
         .members_  = {"林舟", "夏禾"},
         .messages_ = {{"夏禾", "夏", "#F4DBCC", "周二", "地图还没下载，等我一下。"}},
         },
        {
         .title_    = "胶片交换站",
         .avatar_   = "胶",
         .color_    = "#E9D9F1",
         .members_  = {"林舟", "陈一诺", "顾川"},
         .messages_ = {{"顾川", "顾", "#DAE6F0", "周一", "那卷黑白片已经冲出来了。"}},
         .unread_   = 1,
         },
    };
}

}
