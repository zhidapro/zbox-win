#include "habit_ui.hpp"
#include "light_app_titlebar.hpp"
#include "search_edit.hpp"
#include <powrprof.h>
#include <array>
using namespace zbox;
namespace zbox::habitapp {
HWND mainWindow{},controller{},reminder{};std::unique_ptr<NativeEndpoint> endpoint;std::unique_ptr<Store> store;ui::ReminderContext context;PluginManifest manifest;std::filesystem::path root;Preferences preferences;std::map<std::string,std::string> settings;
namespace {
constexpr UINT Request=WM_APP+1,ParentClosed=WM_APP+2;
ui::LightAppTitleBar titleBar;
constexpr int Header=ui::LightAppTitleBar::Height;
Surface mainSurface,popup;int tab=0;bool weekView=false,handled=true,expired=false,archived=false,statsByHabit=false,sessionActive=true;std::string selectedDay=Day(),weekAnchor=Day(),month=Day().substr(0,8)+"01",groupFilter,search,statHabit;int statRange=7;std::vector<Occurrence> displayRows,statsRows;std::vector<Habit> displayHabits;std::vector<std::string> calendarDays;std::vector<Group> groups;Occurrence currentReminder;bool summary=false;std::vector<Occurrence> missedRows;double popupStarted=0;RECT popupTarget{};bool scheduling=false;RECT normalWindow{};
void SavePlacement(){if(normalWindow.right<=normalWindow.left)return;std::ostringstream out;out<<normalWindow.left<<' '<<normalWindow.top<<' '<<normalWindow.right-normalWindow.left<<' '<<normalWindow.bottom-normalWindow.top;SaveLightAppDocument(root,ID,"window.txt",out.str());}
void RestorePlacement(){auto bytes=ReadLightAppDocument(root,ID,"window.txt");std::istringstream in(bytes);int x,y,w,h;std::string extra;if(!(in>>x>>y>>w>>h)||in>>extra||w<400||h<400||w>16000||h>16000)return;RECT rect{x,y,x+w,y+h};MONITORINFO monitor{sizeof(monitor)};if(!GetMonitorInfoW(MonitorFromRect(&rect,MONITOR_DEFAULTTONEAREST),&monitor))return;w=std::min(w,int(monitor.rcWork.right-monitor.rcWork.left));h=std::min(h,int(monitor.rcWork.bottom-monitor.rcWork.top));x=std::clamp(x,int(monitor.rcWork.left),int(monitor.rcWork.right)-w);y=std::clamp(y,int(monitor.rcWork.top),int(monitor.rcWork.bottom)-h);SetWindowPos(mainWindow,nullptr,x,y,w,h,SWP_NOZORDER|SWP_NOACTIVATE);}
void HideReminder(){if(reminder&&IsWindowVisible(reminder)){KillTimer(controller,3);ShowWindow(reminder,SW_HIDE);endpoint->Usage("reminder",false);}}
std::wstring GroupLabel(const std::string& id){for(auto&g:groups)if(g.id==id){if(context.english){if(g.name=="身心健康")return L"Wellbeing";if(g.name=="学习成长")return L"Learning";if(g.name=="生活日常")return L"Everyday";}return Wide(g.name);}return L"";}
std::wstring Frequency(const Habit& h){if(h.frequency=="weekdays")return Tr(L"周一至周五",L"Mon–Fri");if(h.frequency=="days")return Tr(L"指定星期",L"Selected weekdays");if(h.frequency=="weekly")return Tr(L"每周 ",L"Weekly ")+std::to_wstring(h.weeklyDays)+Tr(L" 天",L" days");if(h.frequency=="interval")return Tr(L"每隔 ",L"Every ")+std::to_wstring(h.interval)+Tr(L" 天",L" days");return Tr(L"每天",L"Every day");}
std::wstring Lower(std::wstring s){for(auto&c:s)c=wchar_t(towlower(c));return s;}
std::string MonthEnd(const std::string& d){auto next=AddDays(d,32);return AddDays(next.substr(0,8)+"01",-1);}
void ShiftMonth(int offset){if(weekView){weekAnchor=AddDays(weekAnchor,offset*7);month=weekAnchor.substr(0,8)+"01";}else month=(offset>0?AddDays(MonthEnd(month),1):AddDays(month,-1)).substr(0,8)+"01";selectedDay.clear();Refresh();}
void MenuMore(){auto id=ui::PopupMenu(mainWindow,{{1,Tr(L"查看已归档习惯",L"Show archived habits"),archived},{2,Tr(L"管理分组",L"Manage groups")},{3,Tr(L"备份全部数据…",L"Back up all data…")},{4,Tr(L"恢复备份…",L"Restore backup…")},{5,Tr(L"清空全部数据…",L"Clear all data…")}},context);if(id==1){archived=!archived;Refresh();}if(id==2)ManageGroups();if(id==3)Backup();if(id==4)Restore();if(id==5&&Confirm(mainWindow,L"清空全部习惯数据？",L"Clear all habit data?",L"全部习惯、分组与记录将被永久删除，建议先备份。",L"This permanently removes all habits, groups and records. Consider making a backup first.",L"清空数据",L"Clear data")){store->Clear();Refresh();ScheduleNext();}}
constexpr int ContentTop=164;
constexpr int CalendarWidth=290;
constexpr int CalendarRight=24+CalendarWidth+24;
constexpr UINT Centered=DT_CENTER|DT_VCENTER|DT_SINGLELINE;
constexpr UINT RightAligned=DT_RIGHT|DT_VCENTER|DT_SINGLELINE;
constexpr UINT Ellipsis=DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS;

std::wstring CalendarDate(const std::string& day,const wchar_t* zh,const wchar_t* en){
    SYSTEMTIME date{};
    date.wYear=WORD(std::stoi(day.substr(0,4)));
    date.wMonth=WORD(std::stoi(day.substr(5,2)));
    date.wDay=WORD(std::stoi(day.substr(8,2)));
    wchar_t formatted[80]{};
    GetDateFormatEx(context.english?L"en-US":L"zh-CN",0,&date,context.english?en:zh,formatted,ARRAYSIZE(formatted),nullptr);
    return formatted[0]?formatted:Wide(day);
}
COLORREF ProgressColor(const ui::ThemePalette& p){
    return ui::IsDark(context)||context.skin==ui::Skin::Minimal||context.skin==ui::Skin::Rose?p.accent:RGB(38,146,148);
}
struct HabitProgress {
    double value=0,target=0;
    std::wstring unit;
    std::wstring Label() const {return Wide(Number(value)+" / "+Number(target))+L" "+unit;}
};
HabitProgress Progress(const Habit& habit,const std::string& day,const std::vector<Occurrence>& rows){
    const bool each=habit.goal=="each";
    HabitProgress result{0,each?double(habit.times.size()):habit.target,each?Tr(L"次",L"times"):Wide(habit.unit)};
    for(const auto& row:rows)
        if(row.day==day&&row.status=="completed"&&habit.Shares(row.habit))result.value+=each?1:row.amount;
    return result;
}
void GroupChoice(Surface& s,int x,int y,int width,int height,bool forHabits=false){
    std::vector<std::wstring> options{forHabits?Tr(L"全部习惯",L"All habits"):Tr(L"全部分组",L"All groups")};
    int selection=0;
    for(size_t i=0;i<groups.size();++i){
        options.push_back(GroupLabel(groups[i].id));
        if(groups[i].id==groupFilter)selection=int(i+1);
    }
    s.Choice(1020,options,selection,x,y,width,height);
}
void Calendar(Surface& s,int width){
    const auto p=ui::Colors(context);
    const auto now=double(time(nullptr));
    const auto today=Day(now);
    const auto begin=Week(weekView?weekAnchor:month);
    const int count=weekView?7:((DayDistance(begin,MonthEnd(month))+7)/7)*7;
    const auto end=AddDays(begin,count-1);
    store->Ensure(begin,end);
    const auto calendarRecords=store->Occurrences(begin,end);
    const auto habits=store->Habits();
    const int top=ContentTop,right=CalendarRight,area=width-right-24;
    const int legend=top+126+(count/7)*42+10;
    const int cardHeight=legend-top+82;
    s.Card(24,top,CalendarWidth,cardHeight);
    s.Label(CalendarDate(weekView?weekAnchor:month,L"yyyy'年'M'月'",L"MMMM yyyy"),42,top+14,190,28,type::sectionTitle,CLR_INVALID,Ellipsis);
    for(int id:{1010,1011}){
        const auto arrow=id==1010?L"‹":L"›";
        s.Btn(id,arrow,arrow,id==1010?240:272,top+14,24,27);
        s.buttons[id]={.look=ButtonLook::Link,.ink=p.ink,.background=p.surface};
    }
    s.Block(42,top+53,254,34,p.soft,8);
    s.Btn(1014,L"月视图",L"Month",46,top+56,122,28);
    s.Btn(1015,L"周视图",L"Week",170,top+56,122,28);
    s.buttons[1014]={.look=ButtonLook::Soft,.selected=!weekView,.background=p.soft};
    s.buttons[1015]={.look=ButtonLook::Soft,.selected=weekView,.background=p.soft};
    const wchar_t* dayZh[]={L"一",L"二",L"三",L"四",L"五",L"六",L"日"};
    const wchar_t* dayEn[]={L"M",L"T",L"W",L"T",L"F",L"S",L"S"};
    for(int i=0;i<7;++i)s.Label(context.english?dayEn[i]:dayZh[i],42+i*37,top+100,32,22,type::caption,p.secondary,Centered);
    std::map<std::string,unsigned> dots;
    for(const auto& row:calendarRecords)
        dots[row.day]|=row.status=="completed"?2u:row.status=="ignored"?4u:1u;
    calendarDays.clear();
    for(int i=0;i<count;++i){
        const auto day=AddDays(begin,i);
        calendarDays.push_back(day);
        const auto label=std::to_wstring(std::stoi(day.substr(8)));
        const int id=1100+i;
        s.Btn(id,label.c_str(),label.c_str(),42+(i%7)*37,top+126+(i/7)*42,32,37,day==selectedDay);
        const auto ink=day==today?p.accent:!weekView&&day.substr(0,7)!=month.substr(0,7)?Mix(p.surface,p.secondary,56):p.ink;
        s.buttons[id]={.look=ButtonLook::Date,.ink=ink,.background=p.surface,.dateDots=dots[day],.style=day==today?type::control:type::body};
    }
    s.Block(42,legend,254,1,p.line);
    const std::wstring keys[]={Tr(L"待提醒",L"Upcoming"),Tr(L"已完成",L"Completed"),Tr(L"已忽略",L"Skipped")};
    const COLORREF keyColors[]={p.accent,ProgressColor(p),p.secondary};
    for(int i=0;i<3;++i){
        const int x=42+i*84;
        s.Block(x,legend+19,6,6,keyColors[i],3);
        s.Label(keys[i],x+9,legend+10,74,24,type::caption,keyColors[i]);
    }
    s.Btn(1012,L"回到今天",L"Today",37,legend+39,84,30);
    s.Btn(1013,L"取消日期选择",L"Clear selection",183,legend+39,116,30);
    for(int id:{1012,1013})s.buttons[id]={.look=ButtonLook::Link,.background=p.surface};
    const int todayY=top+cardHeight+16;
    const Statistics todayStats(store->Occurrences(today,today));
    s.Card(24,todayY,CalendarWidth,124);
    s.Label(Tr(L"今天的小积累",L"Today, so far"),42,todayY+14,168,24,type::headline);
    s.Label(CalendarDate(today,L"M/d",L"M/d"),235,todayY+14,61,24,type::caption,p.secondary,RightAligned);
    const wchar_t* todayLabels[]={L"提醒",L"完成",L"忽略"};
    const wchar_t* todayEnglish[]={L"Reminded",L"Done",L"Skipped"};
    const int todayValues[]={todayStats.reminded,todayStats.completed,todayStats.ignored};
    for(int i=0;i<3;++i){
        const int x=42+i*90;
        s.Label(Tr(todayLabels[i],todayEnglish[i]),x,todayY+52,76,18,type::caption,p.secondary);
        s.Label(std::to_wstring(todayValues[i]),x,todayY+73,76,30,{22,FW_SEMIBOLD});
    }
    s.leftHeight=todayY+148;

    const auto heading=selectedDay.empty()?Tr(L"接下来的 10 条提醒",L"Your next 10 reminders"):
        CalendarDate(selectedDay,L"M'月'd'日'dddd",L"dddd, MMM d");
    const bool wrap=area<550;
    const int filterX=wrap?right:right+area-312,filterY=top+(wrap?38:0);
    s.Label(heading,right,top,wrap?area:area-324,32,type::sectionTitle,CLR_INVALID,Ellipsis);
    s.Btn(1016,L"已完成/忽略",L"Handled",filterX,filterY,98,30);
    s.Btn(1017,L"已过期",L"Overdue",filterX+106,filterY,86,30);
    s.buttons[1016]={.look=ButtonLook::Filter,.selected=handled,.style=type::caption};
    s.buttons[1017]={.look=ButtonLook::Filter,.selected=expired,.style=type::caption};
    GroupChoice(s,filterX+200,filterY,112,30);
    for(int id:{1016,1017,1020})EnableWindow(s.controls.at(id).window,!selectedDay.empty());
    s.Label(selectedDay.empty()?Tr(L"仅当前日历范围内，从现在起的未完成提醒",L"Pending reminders from now, within this period"):
        Tr(L"按计划时间排列 · 点击事项查看记录",L"By scheduled time · Open an item to see its log"),
        right,filterY+38,area,22,type::caption,p.secondary,Ellipsis);
    const auto rangeStart=selectedDay.empty()?(weekView?begin:month):selectedDay;
    const auto rangeEnd=selectedDay.empty()?(weekView?end:MonthEnd(month)):selectedDay;
    const auto records=store->Occurrences(rangeStart,rangeEnd);
    std::vector<Occurrence> pending,closed;
    displayRows.clear();
    for(const auto& row:records){
        if(selectedDay.empty()){
            if(row.status!="pending"||row.nextAt<now)continue;
        }else{
            if(!groupFilter.empty()&&row.habit.group!=groupFilter)continue;
            if(!handled&&row.status!="pending")continue;
            if(!expired&&row.status=="pending"&&row.nextAt<now)continue;
        }
        (row.status=="pending"?pending:closed).push_back(row);
    }
    if(selectedDay.empty()&&pending.size()>10)pending.resize(10);
    int y=filterY+73;
    auto drawRows=[&](const std::wstring& title,const std::vector<Occurrence>& rows){
        if(rows.empty())return;
        constexpr int rowHeight=67;
        s.Label(title+L" · "+std::to_wstring(rows.size()),right,y,area,20,type::badge,p.secondary);
        y+=25;
        s.Card(right,y,area,int(rows.size())*rowHeight);
        for(const auto& row:rows){
            const int index=int(displayRows.size());
            displayRows.push_back(row);
            const bool overdue=row.nextAt<now&&row.status=="pending";
            const bool done=row.status=="completed";
            const int nameX=right+111,nameWidth=area-275;
            if(selectedDay.empty())s.Label(CalendarDate(row.day,L"M/d",L"M/d"),right+12,y+11,44,19,type::caption,p.secondary);
            s.Label(Wide(row.time),right+12,y+(selectedDay.empty()?28:18),46,27,type::caption,p.secondary);
            s.Glyph(row.habit.kind,right+61,y+14,38);
            const auto name=Wide(row.habit.name);
            s.Btn(4500+index,name.c_str(),name.c_str(),nameX,y+9,std::min(nameWidth,std::max(58,MulDiv(MeasureText(s.window,name,type::rowTitle).cx,96,GetDpiForWindow(s.window))+12)),25);
            s.buttons[4500+index]={.look=ButtonLook::Link,.ink=p.ink,.background=p.surface,.style=type::rowTitle};
            auto description=GroupLabel(row.habit.group)+L" · "+Progress(row.habit,row.day,records).Label();
            if(overdue)description+=Tr(L" · 已过期",L" · Overdue");
            if(row.snoozes)description+=Tr(L" · 已延后",L" · Snoozed");
            s.Label(description,nameX,y+35,nameWidth,22,type::caption,p.secondary,Ellipsis);
            const auto action=row.status!="pending"?(done?Tr(L"已完成",L"Done"):Tr(L"已忽略",L"Skipped")):
                overdue?Tr(L"补记",L"Log"):row.habit.goal=="each"?Tr(L"完成",L"Done"):L"+"+Wide(Number(row.habit.increment)+" "+row.habit.unit);
            const int actions=right+area-146;
            s.Btn(2000+index,action.c_str(),action.c_str(),actions,y+19,99,28);
            s.buttons[2000+index]={.look=row.status=="pending"?ButtonLook::Regular:ButtonLook::Link,
                .icon=row.status!="pending"&&!done?nullptr:L"check",
                .ink=done?ProgressColor(p):row.status=="ignored"?p.secondary:p.ink,.background=p.surface,.style=row.status=="pending"?type::badge:type::caption};
            EnableWindow(s.controls.at(2000+index).window,row.day<=today);
            s.Btn(1500+index,L"更多操作",L"More actions",right+area-38,y+18,28,30);
            s.buttons[1500+index]={.look=ButtonLook::Link,.iconOnly=true,.icon=L"more",.ink=p.secondary,.background=p.surface};
            y+=rowHeight;
            if(&row!=&rows.back())s.Block(right+1,y,area-2,1,p.line);
        }
        y+=14;
    };
    drawRows(Tr(L"待办与提醒",L"Upcoming & pending"),pending);
    drawRows(Tr(L"已处理",L"Handled"),closed);
    if(displayRows.empty()){
        s.Card(right,y,area,228);
        s.Glyph("book",right+(area-48)/2,y+30,48);
        s.Label(habits.empty()?Tr(L"从一个小习惯开始",L"Start a small ritual"):Tr(L"这段时间，留给自己",L"A little space for yourself"),
            right+16,y+89,area-32,30,type::headline,CLR_INVALID,Centered);
        s.Label(Tr(L"试试其他日期或筛选，也可以新建一个习惯。",L"Try another date or filter, or create a habit."),
            right+20,y+125,area-40,26,type::caption,p.secondary,Centered|DT_END_ELLIPSIS);
        s.Btn(1040,L"新建习惯",L"New habit",right+(area-126)/2,y+166,126,32,true);
        s.buttons[1040].background=p.surface;
        y+=242;
    }
    s.Label(Tr(L"打卡会累加当日目标；忽略只影响本次提醒。",L"Check-ins add to your goal. Skipping affects this occurrence only."),
        right,y,area,24,type::caption,p.secondary,Ellipsis);
    s.contentHeight=y+48;
}
void Habits(Surface& s,int width){
    const auto p=ui::Colors(context);
    int x=24;
    const int toolbar=ContentTop,searchX=width-204;
    const auto searchBox=s.Edit(1021,search,searchX,toolbar,180,34,false,100,22);
    ui::SetSearchHint(searchBox,Tr(L"搜索习惯",L"Search habits").c_str(),context);
    s.Btn(1031,L"搜索习惯",L"Search habits",searchX+4,toolbar+4,26,26);
    s.buttons[1031]={.look=ButtonLook::Link,.iconOnly=true,.icon=L"search",.ink=p.secondary,.background=p.surface};
    if(118+int(groups.size())*112+42>=searchX){
        GroupChoice(s,x,toolbar,212,34,true);
        x+=222;
    }else{
        s.Btn(1200,L"全部习惯",L"All habits",x,toolbar,92,32);
        s.buttons[1200]={.look=ButtonLook::Soft,.selected=groupFilter.empty()&&!archived};
        x+=100;
        for(size_t i=0;i<groups.size();++i){
            const auto title=GroupLabel(groups[i].id);
            const int id=1201+int(i);
            s.Btn(id,title.c_str(),title.c_str(),x,toolbar,104,32);
            s.buttons[id]={.look=ButtonLook::Soft,.selected=groupFilter==groups[i].id&&!archived};
            x+=112;
        }
    }
    s.Btn(1030,L"更多操作",L"More actions",x,toolbar,34,32);
    s.buttons[1030]={.iconOnly=true,.icon=L"more"};
    displayHabits.clear();
    const auto query=Lower(Wide(search));
    for(const auto& habit:store->Habits())
        if(habit.archived==archived&&(groupFilter.empty()||groupFilter==habit.group)&&
           (query.empty()||Lower(Wide(habit.name)).find(query)!=std::wstring::npos))displayHabits.push_back(habit);
    const int cardMinimum=context.english?240:225;
    const int columns=std::max(1,(width-48+16)/(cardMinimum+16));
    const int cell=(width-48-(columns-1)*16)/columns;
    const auto today=Day();
    const auto rows=store->Occurrences(today,today);
    constexpr int start=218,cardHeight=232;
    for(size_t i=0;i<displayHabits.size();++i){
        const auto& habit=displayHabits[i];
        const int cx=24+int(i%columns)*(cell+16),cy=start+int(i/columns)*(cardHeight+16);
        const auto progress=Progress(habit,today,rows);
        const double ratio=std::clamp(progress.target>0?progress.value/progress.target:0.,0.,1.);
        s.Card(cx,cy,cell,cardHeight);
        s.Glyph(habit.kind,cx+18,cy+18,38);
        s.Label(GroupLabel(habit.group),cx+62,cy+19,cell-80,38,type::caption,p.secondary,RightAligned|DT_END_ELLIPSIS);
        s.Label(Wide(habit.name),cx+18,cy+66,cell-36,26,type::headline,CLR_INVALID,Ellipsis);
        std::wstring schedule=Frequency(habit)+L" · ";
        for(size_t j=0;j<habit.times.size();++j){
            if(j)schedule+=L" / ";
            schedule+=Wide(habit.times[j]);
        }
        s.Label(schedule,cx+18,cy+97,cell-36,39,type::caption,p.secondary,DT_WORDBREAK|DT_END_ELLIPSIS);
        s.Block(cx+18,cy+141,cell-36,6,p.soft,3);
        s.Block(cx+18,cy+141,std::max(6,int((cell-36)*ratio)),6,ProgressColor(p),3);
        s.Label(progress.Label(),cx+18,cy+160,cell-105,25,type::caption,p.secondary,Ellipsis);
        const auto state=habit.archived?Tr(L"已归档",L"Archived"):habit.paused?Tr(L"已暂停",L"Paused"):
            std::to_wstring(int(ratio*100))+L"%";
        s.Label(state,cx+cell-92,cy+160,74,25,type::caption,p.secondary,RightAligned);
        s.Block(cx+18,cy+191,cell-36,1,p.line);
        s.Btn(3500+int(i),L"记录与详情",L"History & details",cx+14,cy+197,context.english?139:124,28);
        s.buttons[3500+int(i)]={.look=ButtonLook::Link,.icon=L"clock",.background=p.surface,.style=type::caption};
        s.Btn(3000+int(i),L"编辑",L"Edit",cx+cell-80,cy+197,62,28);
        s.buttons[3000+int(i)]={.icon=L"edit",.background=p.surface,.style=type::badge};
    }
    s.contentHeight=start+((int(displayHabits.size())+columns-1)/columns)*(cardHeight+16)+8;
    if(displayHabits.empty()){
        s.Card(24,start,width-48,230);
        s.Glyph("book",(width-48)/2,start+38,48);
        s.Label(Tr(L"还没有这样的习惯",L"No habits here yet"),48,start+102,width-96,30,type::headline,CLR_INVALID,Centered);
        s.Btn(1040,L"新建习惯",L"New habit",(width-126)/2,start+150,126,32,true);
        s.buttons[1040].background=p.surface;
        s.contentHeight=start+254;
    }
}
void Stats(Surface&s,int width){
    const auto p=ui::Colors(context);
    const auto teal=ProgressColor(p);
    if(selectedDay.empty()||selectedDay>Day())selectedDay=Day();
    s.Label(statsByHabit?Tr(L"每个习惯，都看得更清楚",L"A closer look at each habit"):
        Tr(L"每天，都有一点进步",L"Small steps add up"),24,ContentTop,width-472,30,type::sectionTitle);
    s.Label(Tr(L"提醒按首次送达去重；延后重弹不重复计数。",L"Reminders count unique occurrences, excluding repeat snoozes."),
        24,ContentTop+33,width-48,20,type::caption,p.secondary,Ellipsis);
    s.Btn(1310,L"‹",L"‹",width-370,ContentTop,30);
    s.Label(Wide(selectedDay),width-330,ContentTop,114,32,type::reading,p.ink,Centered);
    s.Btn(1311,L"›",L"›",width-206,ContentTop,30);
    EnableWindow(s.controls[1311].window,selectedDay<Day());
    s.Btn(1302,L"导出 CSV",L"Export CSV",width-162,ContentTop,138,32);
    s.buttons[1302].icon=L"download";
    s.Btn(1300,L"按日期",L"By date",24,ContentTop+65,88,38);
    s.Btn(1301,L"按习惯",L"By habit",120,ContentTop+65,88,38);
    s.buttons[1300]={.look=ButtonLook::Soft,.selected=!statsByHabit};
    s.buttons[1301]={.look=ButtonLook::Soft,.selected=statsByHabit};
    auto habits=store->Habits();
    statsRows.clear();
    int metricsY=ContentTop+122;
    std::string from=selectedDay;
    if(statsByHabit){
        std::vector<std::wstring> names;
        int index=0;
        for(size_t i=0;i<habits.size();++i){
            names.push_back(Wide(habits[i].name)+(habits[i].archived?Tr(L"（已归档）",L" (archived)"):L""));
            if(habits[i].id==statHabit)index=int(i);
        }
        from=statRange?AddDays(selectedDay,1-statRange):std::min(selectedDay,store->FirstDay(statHabit).value_or(selectedDay));
        if(!habits.empty()){
            const auto& habit=habits[index];
            statHabit=habit.id;
            if(!statRange)from=std::min(selectedDay,store->FirstDay(statHabit).value_or(selectedDay));
            s.Label(Tr(L"选择习惯",L"Choose habit"),width-330,ContentTop+65,88,34,type::caption,p.secondary);
            s.Choice(1303,names,index,width-236,ContentTop+65,212,34);
            s.Card(24,metricsY,width-48,68);
            s.Glyph(habit.kind,42,metricsY+15,38);
            s.Label(Wide(habit.name),92,metricsY+12,width-518,24,type::headline,CLR_INVALID,Ellipsis);
            s.Label(Frequency(habit)+L" · "+Wide(Number(habit.target)+" "+habit.unit),92,metricsY+36,width-518,20,type::caption,p.secondary,Ellipsis);
            s.Label(Wide(from+" – "+selectedDay),width-430,metricsY+18,204,32,type::caption,p.secondary,RightAligned);
            s.Choice(1304,{Tr(L"最近 7 天",L"Last 7 days"),Tr(L"最近 30 天",L"Last 30 days"),Tr(L"全部历史",L"All history")},
                statRange==7?0:statRange==30?1:2,width-204,metricsY+16,162,34);
            metricsY+=86;
        }
    }
    const auto first=selectedDay.substr(0,8)+"01";
    const auto chartStart=std::min({from,first,AddDays(selectedDay,-6)});
    const auto all=store->Occurrences(chartStart,selectedDay,statsByHabit?statHabit:std::string{});
    std::map<std::string,std::vector<const Occurrence*>> byDay;
    for(const auto& occurrence:all){
        if(statsByHabit&&occurrence.habit.id!=statHabit)continue;
        byDay[occurrence.day].push_back(&occurrence);
        if(occurrence.day>=from)statsRows.push_back(occurrence);
    }
    Statistics total(statsRows);int values[]={total.reminded,total.completed,total.ignored,total.snoozed};const wchar_t*zh[]={L"提醒次数",L"完成次数",L"忽略次数",L"延后次数"};const wchar_t*en[]={L"Reminded",L"Completed",L"Skipped",L"Snoozed"};int cell=(width-84)/4;
    for(int i=0;i<4;++i){int x=24+i*(cell+12);s.Card(x,metricsY,cell,94);s.Label(Tr(zh[i],en[i]),x+18,metricsY+15,cell-36,23,type::caption,p.secondary);s.Label(std::to_wstring(values[i]),x+18,metricsY+45,cell-36,36,{30,FW_SEMIBOLD});}
    int chartY=metricsY+120,chartWidth=width-365,heatX=width-309;s.Card(24,chartY,chartWidth,298);s.Label(Tr(L"近 7 天的节奏",L"Your last 7 days"),42,chartY+14,chartWidth-36,26,type::headline);s.Label(Tr(L"点击查看当天记录",L"Select a day to see its records"),42,chartY+47,chartWidth-36,20,type::caption,p.secondary);
    calendarDays.clear();int chartCell=(chartWidth-48)/7,peak=1;std::vector<std::array<int,3>> counts;
    for(int i=0;i<7;++i){auto day=AddDays(selectedDay,i-6);calendarDays.push_back(day);std::vector<Occurrence> rows;for(auto occurrence:byDay[day])rows.push_back(*occurrence);Statistics n(rows);counts.push_back({n.reminded,n.completed,n.ignored});peak=std::max({peak,n.reminded,n.completed,n.ignored});}
    for(int i=0;i<7;++i){int x=48+i*chartCell;for(int j=0;j<3;++j){int bar=112*counts[i][j]/peak;if(bar)s.Block(x+chartCell/2-20+j*14,chartY+208-bar,11,bar,j==0?p.accent:j==1?teal:p.secondary,3);}auto label=Wide(calendarDays[i].substr(5));s.Btn(1400+i,label.c_str(),label.c_str(),x,chartY+220,chartCell-4,27);s.buttons[1400+i]={.look=ButtonLook::Link,.ink=p.secondary,.background=p.surface,.style=type::caption};}
    const std::wstring legend[]={Tr(L"提醒",L"Reminded"),Tr(L"完成",L"Done"),Tr(L"忽略",L"Skipped")};
    const COLORREF series[]={p.accent,teal,p.secondary};
    for(int i=0;i<3;++i){
        const int x=42+i*84;
        s.Block(x,chartY+268,7,7,series[i],2);
        s.Label(legend[i],x+12,chartY+260,70,22,type::caption,p.secondary);
    }
    s.Card(heatX,chartY,285,298);s.Label(Tr(L"当月习惯达成",L"This month’s habit goals"),heatX+18,chartY+14,249,26,type::headline);s.Label(Tr(L"颜色越深，达标习惯越多",L"Darker days mean more goals met"),heatX+18,chartY+47,249,22,type::caption,p.secondary);
    int offset=(Weekday(first)+5)%7,days=std::stoi(MonthEnd(first).substr(8));
    for(int i=0;i<days;++i){auto day=AddDays(first,i);double progress=0;int planned=0;for(auto&h:habits){if(statsByHabit&&h.id!=statHabit)continue;double amount=0;int completed=0,records=0;for(auto o:byDay[day])if(h.Shares(o->habit)){++records;if(o->status=="completed"){amount+=o->amount;++completed;}}if(records){++planned;double percent=h.goal=="each"?double(completed)/std::max(size_t(1),h.times.size()):amount/h.target;progress+=statsByHabit?std::min(1.,percent):percent>=1?1:0;}}if(planned)progress/=planned;auto label=std::to_wstring(i+1);int pos=i+offset;s.Btn(1450+i,label.c_str(),label.c_str(),heatX+18+(pos%7)*36,chartY+83+(pos/7)*29,31,25);bool future=day>selectedDay;EnableWindow(s.controls[1450+i].window,!future);double alpha=future?.03:.08+progress*.75;auto mix=[&](int a,int b){return int(a+(b-a)*alpha);};s.buttons[1450+i]={.look=ButtonLook::Date,.fill=RGB(mix(GetRValue(p.surface),GetRValue(teal)),mix(GetGValue(p.surface),GetGValue(teal)),mix(GetBValue(p.surface),GetBValue(teal))),.background=p.surface,.style=type::caption};}
    s.Label(Tr(L"未来日期不参与达成率计算。",L"Future days are excluded from progress."),heatX+18,chartY+264,249,24,type::caption,p.secondary,DT_WORDBREAK);
    int y=chartY+322;s.Label(statsByHabit?Tr(L"每天的提醒记录",L"Daily reminder history"):Tr(L"当天习惯",L"Habits on this day"),24,y,width-48,28,type::sectionTitle);y+=40;
    int metricX=width-340;s.Label(statsByHabit?Tr(L"日期",L"Date"):Tr(L"习惯",L"Habit"),24,y,200,22,type::tableHeader,p.secondary);s.Label(Tr(L"完成量 / 目标",L"Progress / goal"),width-510,y,160,22,type::tableHeader,p.secondary);for(int i=0;i<4;++i)s.Label(Tr(zh[i],en[i]),metricX+i*78,y,74,22,type::tableHeader,p.secondary);y+=32;
    displayRows.clear();displayHabits.clear();
    auto row=[&](int id,const std::wstring& title,const Habit& h,const std::string& day){std::vector<Occurrence> rows;double amount=0;int completed=0;for(auto o:byDay[day])if(h.Shares(o->habit)){rows.push_back(*o);if(o->status=="completed"){amount+=o->amount;++completed;}}Statistics n(rows);s.Btn(id,title.c_str(),title.c_str(),24,y,std::min(std::max(110,MulDiv(MeasureText(s.window,title,type::body).cx,96,GetDpiForWindow(s.window))+14),width-550),34);s.buttons[id]={.look=ButtonLook::Link,.style=type::body};s.Block(24,y+37,width-48,1,p.line);s.Label(h.goal=="each"?std::to_wstring(completed)+L" / "+std::to_wstring(h.times.size()):Wide(Number(amount)+" / "+Number(h.target)+" "+h.unit),width-510,y,160,34,type::body);int values[]={n.reminded,n.completed,n.ignored,n.snoozed};for(int i=0;i<4;++i)s.Label(std::to_wstring(values[i]),metricX+i*78,y,74,34,type::body);y+=46;};
    if(statsByHabit){auto h=std::find_if(habits.begin(),habits.end(),[](auto&h){return h.id==statHabit;});if(h!=habits.end()){for(auto day=selectedDay;day>=from&&calendarDays.size()<3661;day=AddDays(day,-1)){int id=8000+int(calendarDays.size());calendarDays.push_back(day);row(id,Wide(day),*h,day);}}}else{for(auto&h:habits){displayHabits.push_back(h);row(5000+int(displayHabits.size())-1,Wide(h.name),h,selectedDay);}}
    s.contentHeight=y+24;
}

void BuildMain(){
    if(!mainWindow||!store||IsIconic(mainWindow))return;
    auto& s=mainSurface;
    // Keep the current frame visible while a page replaces its child windows.
    struct PageRedraw {
        HWND window;
        explicit PageRedraw(HWND hwnd):window(IsWindowVisible(hwnd)?hwnd:nullptr){
            if(window)SendMessageW(window,WM_SETREDRAW,FALSE,0);
        }
        ~PageRedraw(){
            if(!window)return;
            SendMessageW(window,WM_SETREDRAW,TRUE,0);
            RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
        }
    } redraw(mainWindow);
    s.loading=true;
    s.Clear();
    RECT client{};
    GetClientRect(mainWindow,&client);
    const int width=MulDiv(client.right,96,GetDpiForWindow(mainWindow));
    s.width=width;
    s.footer=34;
    s.bodyTop=ContentTop-8;
    s.splitX=tab==0?CalendarRight-12:0;
    groups=store->Groups();
    const auto p=ui::Colors(context);
    s.Label(Tr(L"习惯提醒",L"Habit Reminders"),84,22,width-460,32,type::windowTitle);
    s.Label(Tr(L"给日常一点温柔的秩序",L"A little rhythm for everyday life"),84,54,width-460,22,type::caption,p.secondary);
    const bool paused=store->Metadata("pausedDay")==Day();
    const bool dark=ui::IsDark(context);
    s.Btn(1005,paused?L"恢复提醒":L"暂停今天",paused?L"Resume reminders":L"Pause today",width-310,30,154,32);
    s.buttons[1005]={.icon=paused?L"play":L"pause",.ink=dark?RGB(241,203,136):RGB(138,87,22),
        .fill=dark?(paused?RGB(98,74,42):RGB(67,55,38)):(paused?RGB(249,226,184):RGB(255,242,222))};
    s.Btn(1004,L"新建习惯",L"New habit",width-144,30,120,32,true);
    s.buttons[1004].icon=L"plus";
    const wchar_t* tabZh[]={L"日历视图",L"我的习惯",L"统计回顾"};
    const wchar_t* tabEn[]={L"Calendar view",L"My habits",L"Insights"};
    const wchar_t* icons[]={L"grid",L"clipboard",L"chart"};
    s.Block(24,132,width-48,1,p.line);
    for(int i=0,x=24;i<3;++i){
        const int tabWidth=MulDiv(MeasureText(s.window,Tr(tabZh[i],tabEn[i]),type::control).cx,96,GetDpiForWindow(s.window))+34;
        s.Btn(1001+i,tabZh[i],tabEn[i],x,96,tabWidth,36);
        s.buttons[1001+i]={.look=ButtonLook::Tab,.selected=tab==i,.icon=icons[i]};
        x+=tabWidth+20;
    }
    if(tab==0)Calendar(s,width);
    else if(tab==1)Habits(s,width);
    else Stats(s,width);
    s.loading=false;
    s.Arrange();
}
void MainCommand(int id,int notification){if(notification==EN_CHANGE&&id==1021){search=mainSurface.Get(1021);auto edit=mainSurface.controls[1021].window;DWORD a,b;SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&a),reinterpret_cast<LPARAM>(&b));BuildMain();SetFocus(mainSurface.controls[1021].window);SendMessageW(mainSurface.controls[1021].window,EM_SETSEL,a,b);return;}if(notification==CBN_SELCHANGE){if(id==1020){int i=mainSurface.Selected(id);groupFilter=i?groups[i-1].id:"";}if(id==1303){auto list=store->Habits();statHabit=list.at(mainSurface.Selected(id)).id;}if(id==1304){int n=mainSurface.Selected(id);statRange=n==0?7:n==1?30:0;}Refresh();return;}if(notification!=BN_CLICKED)return;
if(id>=1001&&id<=1003){if(tab!=id-1001){tab=id-1001;mainSurface.scroll=0;BuildMain();}}else if(id==1004||id==1040)EditHabit(Template(0),true);else if(id==1031)SetFocus(mainSurface.controls.at(1021).window);else if(id==1005){store->SetMetadata("pausedDay",store->Metadata("pausedDay")==Day()?"":Day());HideReminder();Refresh();ScheduleNext();}else if(id==1010||id==1011)ShiftMonth(id==1010?-1:1);else if(id==1012){selectedDay=Day();weekAnchor=Day();month=selectedDay.substr(0,8)+"01";Refresh();}else if(id==1013){selectedDay.clear();Refresh();}else if(id==1014||id==1015){weekView=id==1015;if(!selectedDay.empty())weekAnchor=selectedDay;selectedDay.clear();Refresh();}else if(id==1016||id==1017){if(id==1016)handled=!handled;else expired=!expired;Refresh();}else if(id>=1100&&id<1142&&tab==0&&size_t(id-1100)<calendarDays.size()){const auto day=calendarDays[id-1100];selectedDay=selectedDay==day?"":day;weekAnchor=day;month=day.substr(0,8)+"01";Refresh();}else if(id>=1200&&id<1250){groupFilter=id==1200?"":groups.at(id-1201).id;Refresh();}else if(id==1030)MenuMore();else if(id==1300||id==1301){statsByHabit=id==1301;Refresh();}else if(id==1302){auto path=PickFile(mainWindow,true,true);if(!path.empty()){std::ofstream out(path,std::ios::binary);out<<CSV(statsRows);if(!out)throw Error("无法保存 CSV 文件。 / Cannot save CSV file.");}}else if(id==1310||id==1311){selectedDay=AddDays(selectedDay,id==1310?-1:1);Refresh();}else if(id>=1400&&id<1407&&tab==2){auto day=calendarDays.at(id-1400);std::vector<Occurrence> rows;for(auto&o:store->Occurrences(day,day))if(!statsByHabit||o.habit.id==statHabit)rows.push_back(o);StatisticsDetails(rows,Wide(day));Refresh();}else if(id>=1450&&id<1481&&tab==2){auto day=AddDays(selectedDay.substr(0,8)+"01",id-1450);std::vector<Occurrence> rows;for(auto&o:store->Occurrences(day,day))if(!statsByHabit||o.habit.id==statHabit)rows.push_back(o);StatisticsDetails(rows,Wide(day));Refresh();}else if(((id>=5000&&id<6000)||(id>=8000&&id<12000))&&tab==2){if(id>=5000&&id<6000&&size_t(id-5000)<displayHabits.size()){statHabit=displayHabits[id-5000].id;statsByHabit=true;Refresh();}else if(id>=8000&&size_t(id-8000)<calendarDays.size()){auto day=calendarDays[id-8000];std::vector<Occurrence> rows;for(auto&o:store->Occurrences(day,day))if(o.habit.id==statHabit)rows.push_back(o);StatisticsDetails(rows,Wide(day));Refresh();}}else if(id>=1500&&id<2000&&size_t(id-1500)<displayRows.size()){auto row=displayRows[id-1500];auto choice=ui::PopupMenu(mainWindow,{{1,Tr(L"查看记录",L"View record")},{2,Tr(L"忽略这次",L"Skip this reminder"),false,row.status=="pending"},{3,Tr(L"撤销处理",L"Undo"),false,row.status!="pending"}},context);if(choice==1)EditRecord(row);if(choice==2||choice==3){store->Update(row.id,choice==2?"ignore":"undo");Refresh();ScheduleNext();}}else if(tab==0&&id>=4500&&size_t(id-4500)<displayRows.size())EditRecord(displayRows[id-4500]);else if(id>=2000&&id<3000&&size_t(id-2000)<displayRows.size())EditRecord(displayRows[id-2000]);else if(id>=3000&&id<3500&&size_t(id-3000)<displayHabits.size())EditHabit(displayHabits[id-3000],false);else if(id>=3500&&id<4000&&size_t(id-3500)<displayHabits.size())HabitDetails(displayHabits[id-3500]);}
void PaintMain(HWND window,HDC dc){
    mainSurface.Paint(dc);
    const auto iconRect=mainSurface.R({24,22,72,70});
    if(RectVisible(dc,&iconRect))ui::ImageFile(dc,ExeDirectory()/ui::ManifestIcon(manifest,context),iconRect);
    RECT client{};
    GetClientRect(window,&client);
    const RECT footer{0,client.bottom-Scale(window,mainSurface.footer),client.right,client.bottom};
    if(RectVisible(dc,&footer)){
        const auto p=ui::Colors(context);
        const bool paused=store->Metadata("pausedDay")==Day();
        const auto status=preferences.background
            ?(paused?Tr(L"今天提醒已暂停",L"Paused for today"):Tr(L"后台提醒已开启",L"Background reminders on"))
            :Tr(L"后台提醒未开启",L"Background reminders off");
        const auto dot=preferences.background&&!paused?ProgressColor(p):p.secondary;
        const int y=client.bottom-Scale(window,20);
        ui::Box(dc,{Scale(window,24),y,Scale(window,30),y+Scale(window,6)},dot,dot,Scale(window,3));
        Text(dc,status,{Scale(window,38),client.bottom-Scale(window,31),client.right-Scale(window,320),client.bottom-Scale(window,3)},type::caption,p.secondary);
        Text(dc,Tr(L"本地保存 · 跟随 ZBox 外观",L"Saved locally · Follows ZBox appearance"),
            {client.right-Scale(window,340),client.bottom-Scale(window,31),client.right-Scale(window,24),client.bottom-Scale(window,3)},
            type::caption,p.secondary,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
    }
    const RECT bar{0,0,client.right,Scale(window,Header)};
    if(RectVisible(dc,&bar))titleBar.Paint(dc);
}
LRESULT CALLBACK MainProc(HWND w,UINT m,WPARAM wp,LPARAM lp){if(m==WM_NCCREATE){mainWindow=w;mainSurface.window=w;SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&mainSurface));return TRUE;}try{if(auto result=titleBar.Message(m,wp,lp))return *result;if((m==WM_MOVE||m==WM_SIZE)&&!IsZoomed(w)&&!IsIconic(w))GetWindowRect(w,&normalWindow);if(m==WM_GETMINMAXINFO){auto info=reinterpret_cast<MINMAXINFO*>(lp);RECT bounds{0,0,Scale(w,840),Scale(w,636)};AdjustWindowRectExForDpi(&bounds,static_cast<DWORD>(GetWindowLongPtrW(w,GWL_STYLE)),FALSE,0,GetDpiForWindow(w));info->ptMinTrackSize={bounds.right-bounds.left,bounds.bottom-bounds.top+Scale(w,Header)-GetSystemMetricsForDpi(SM_CYCAPTION,GetDpiForWindow(w))};return 0;}if(m==WM_SIZE&&store){BuildMain();return 0;}if(m==WM_CLOSE){if(!CloseModals())return 0;SavePlacement();ShowWindow(w,SW_HIDE);endpoint->Usage("main",false);if(!preferences.background)PostQuitMessage(0);return 0;}if(m==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(w,&ps);PaintMain(w,dc);EndPaint(w,&ps);return 0;}if(m==WM_SETTINGCHANGE){Configure();return 0;}}catch(const std::exception&e){ErrorMessage(w,e);return 0;}return SurfaceProc(w,m,wp,lp);}
void Open(){KillTimer(controller,99);if(!mainWindow){auto dpi=GetDpiForSystem();RECT r{0,0,MulDiv(1120,dpi,96),MulDiv(816,dpi,96)};AdjustWindowRectExForDpi(&r,WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,FALSE,0,dpi);r.bottom+=MulDiv(Header,dpi,96)-GetSystemMetricsForDpi(SM_CYCAPTION,dpi);mainWindow=CreateWindowExW(WS_EX_COMPOSITED|WS_EX_TOOLWINDOW,L"zBox.Habit.Main",Tr(L"习惯提醒",L"Habit reminders").c_str(),WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,r.right-r.left,r.bottom-r.top,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);mainSurface.topInset=Header;mainSurface.CreateScrollingBody();mainSurface.command=MainCommand;titleBar.Attach(mainWindow,[]{endpoint->OpenSettings();});mainSurface.Theme();RestorePlacement();}bool visible=IsWindowVisible(mainWindow);Refresh();ShowWindow(mainWindow,SW_RESTORE);SetForegroundWindow(mainWindow);if(!visible)endpoint->Usage("main",true);}
bool SessionAvailable(){LPWSTR value{};DWORD bytes{};bool active=true;if(WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE,WTS_CURRENT_SESSION,WTSSessionInfoEx,&value,&bytes)){auto info=reinterpret_cast<WTSINFOEXW*>(value);if(bytes>=sizeof(WTSINFOEXW)&&info->Level==1)active=info->Data.WTSInfoExLevel1.SessionState==WTSActive&&info->Data.WTSInfoExLevel1.SessionFlags!=WTS_SESSIONSTATE_LOCK;WTSFreeMemory(value);}return active;}
void Dismiss(){PlaySoundW(nullptr,nullptr,0);HideReminder();KillTimer(controller,3);ScheduleNext();}
LRESULT CALLBACK ReminderProc(HWND w,UINT m,WPARAM wp,LPARAM lp){if(m==WM_NCCREATE){popup.window=w;SetWindowLongPtrW(w,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&popup));return TRUE;}if(m==WM_MOUSEACTIVATE)return MA_NOACTIVATE;if(m==WM_CLOSE){Dismiss();return 0;}if(m==WM_KEYDOWN&&wp==VK_ESCAPE){Dismiss();return 0;}return SurfaceProc(w,m,wp,lp);}
void ShowReminder(const Occurrence* row,const std::vector<Occurrence>& missed,bool update=false){
    constexpr int panelWidth=400,padding=24,innerWidth=panelWidth-padding*2;
    const auto palette=ui::Colors(context);
    summary=!row;
    if(&missed!=&missedRows)missedRows=missed;
    if(row&&row!=&currentReminder)currentReminder=*row;

    POINT cursor{};
    GetCursorPos(&cursor);
    const auto display=update?MonitorFromRect(&popupTarget,MONITOR_DEFAULTTONEAREST):
        MonitorFromPoint(cursor,MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(display,&monitor);
    if(!reminder){
        popup.plain=true;
        popup.cornerRadius=10;
        reminder=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"zBox.Habit.Reminder",
            Tr(L"习惯提醒通知",L"Habit reminder notification").c_str(),WS_POPUP|WS_CLIPCHILDREN,
            monitor.rcWork.right-360,monitor.rcWork.top+24,panelWidth,1,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        Check(reminder!=nullptr,"Habit reminder window");
    }else if(!update){
        SetWindowPos(reminder,nullptr,monitor.rcWork.right-360,monitor.rcWork.top+24,0,0,
            SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }

    popup.Clear();
    popup.Theme();
    const auto dpi=GetDpiForWindow(reminder);
    int y=padding;
    auto label=[&](const std::wstring& text,TextStyle style,COLORREF ink,int gap){
        const auto measured=MeasureText(reminder,text,style,innerWidth);
        const int height=std::max(style.size+3,(int(measured.cy)*96+int(dpi)-1)/int(dpi)+1);
        popup.Label(text,padding,y,innerWidth,height,style,ink,DT_WORDBREAK|DT_EDITCONTROL);
        y+=height+gap;
    };
    std::wstring secondary,primary;
    if(summary){
        const auto count=std::to_wstring(missed.size());
        const auto heading=context.english?count+(missed.size()==1?L" reminder was missed":L" reminders were missed"):
            L"有 "+count+L" 条错过的提醒";
        label(heading,type::sectionTitle,palette.ink,8);
        label(Tr(L"休眠或安静时段的记录仍然保留，可在日历中补记。",
            L"History is kept across sleep and quiet hours. You can log progress in the calendar."),type::detail,palette.secondary,20);
        secondary=Tr(L"稍后查看",L"Later");
        primary=Tr(L"查看记录",L"View records");
    }else{
        label(Wide(row->habit.name),type::sectionTitle,palette.ink,8);
        label(row->habit.note.empty()?Tr(L"给自己一点时间，完成这个小习惯。",
            L"Take a moment for this little habit."):Wide(row->habit.note),type::detail,palette.secondary,8);
        const Schedule queued(*store,preferences,double(time(nullptr)));
        const auto waiting=std::count_if(queued.due.begin(),queued.due.end(),[&](const auto& item){return item.id!=row->id;});
        auto hint=Tr(L"习惯提醒",L"Habit Reminders")+L" · "+Wide(row->time)+L" · "+Wide(Number(row->habit.increment)+" "+row->habit.unit);
        if(waiting){
            const auto count=std::to_wstring(waiting);
            hint+=context.english?L" · "+count+L" more waiting":L" · 还有 "+count+L" 条待处理";
        }
        label(hint,type::caption,palette.secondary,12);
        popup.Label(Tr(L"稍后提醒",L"Later"),padding,y,56,26,type::caption,palette.secondary);
        const wchar_t* snoozeZh[]={L"5分钟",L"10分钟",L"30分钟",L"1小时"};
        const wchar_t* snoozeEn[]={L"5 min",L"10 min",L"30 min",L"1 hr"};
        for(int i=0;i<4;++i){
            popup.Btn(10+i,snoozeZh[i],snoozeEn[i],padding+64+i*74,y,66,26);
            popup.buttons[10+i]={.fill=palette.canvas,.style=type::badge};
        }
        y+=26+16;
        secondary=Tr(L"忽略本次",L"Skip this time");
        primary=Tr(L"立刻完成",L"Complete now");
    }
    const int buttonHeight=summary?32:28;
    const auto textWidth=std::max(MeasureText(reminder,secondary,type::control).cx,MeasureText(reminder,primary,type::control).cx);
    const int buttonWidth=std::max(summary?112:88,MulDiv(textWidth,96,dpi)+24);
    popup.Btn(2,secondary.c_str(),secondary.c_str(),panelWidth-padding-buttonWidth*2-10,y,buttonWidth,buttonHeight);
    popup.Btn(1,primary.c_str(),primary.c_str(),panelWidth-padding-buttonWidth,y,buttonWidth,buttonHeight,true);
    const int height=y+buttonHeight+padding;
    popup.contentHeight=height;
    if(!popup.command)popup.command=[](int id,int notification){
        if(notification!=BN_CLICKED)return;
        if(summary){
            if(id==1){selectedDay=Day();weekAnchor=selectedDay;month=selectedDay.substr(0,8)+"01";expired=true;tab=0;Open();}
        }else if(id==1){
            store->Update(currentReminder.id,"complete",currentReminder.habit.increment);
        }else if(id==2){
            store->Update(currentReminder.id,"ignore");
        }else if(id>=10&&id<=13){
            constexpr int minutes[]={5,10,30,60};
            store->Update(currentReminder.id,"snooze",0,"",minutes[id-10]);
        }else return;
        Dismiss();
        if(mainWindow)Refresh();
    };

    const int widthPx=Scale(reminder,panelWidth),heightPx=Scale(reminder,height),gap=Scale(reminder,padding);
    const int x=monitor.rcWork.right-gap-widthPx,yPx=monitor.rcWork.top+gap;
    popupTarget={x,yPx,x+widthPx,yPx+heightPx};
    const int radius=Scale(reminder,popup.cornerRadius*2);
    if(auto region=CreateRoundRectRgn(0,0,widthPx+1,heightPx+1,radius,radius))
        if(!SetWindowRgn(reminder,region,FALSE))DeleteObject(region);
    BOOL animate=FALSE;
    if(!update)SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&animate,0);
    const int slide=animate?Scale(reminder,panelWidth+36):0;
    SetWindowPos(reminder,HWND_TOPMOST,x+slide,yPx,widthPx,heightPx,SWP_NOACTIVATE|SWP_SHOWWINDOW);
    popup.Arrange();
    if(update)return;
    endpoint->Usage("reminder",true);
    if(animate){
        popupStarted=double(GetTickCount64());
        SetTimer(controller,3,15,nullptr);
    }
    if(preferences.sound)PlaySoundChoice();
}
LRESULT CALLBACK ControllerProc(HWND w,UINT m,WPARAM wp,LPARAM lp){try{if(m==WM_TIMER){if(wp==99){KillTimer(w,99);PostQuitMessage(0);return 0;}if(wp==3){double t=std::min(1.,(GetTickCount64()-popupStarted)/240.);int offset=int((popupTarget.right-popupTarget.left+Scale(reminder,36))*(1-t)*(1-t)*(1-t));SetWindowPos(reminder,nullptr,popupTarget.left+offset,popupTarget.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);if(t>=1)KillTimer(w,3);}else ScheduleNext();return 0;}if(m==WM_WTSSESSION_CHANGE){sessionActive=wp!=WTS_SESSION_LOCK&&wp!=WTS_SESSION_LOGOFF&&wp!=WTS_CONSOLE_DISCONNECT&&wp!=WTS_REMOTE_DISCONNECT;if(!sessionActive)HideReminder();ScheduleNext();return 0;}if(m==WM_POWERBROADCAST){if(wp==PBT_APMSUSPEND){sessionActive=false;HideReminder();KillTimer(w,1);}else if(wp==PBT_APMRESUMEAUTOMATIC||wp==PBT_APMRESUMESUSPEND){sessionActive=SessionAvailable();ScheduleNext();}return TRUE;}if(m==WM_TIMECHANGE||m==WM_SETTINGCHANGE){_tzset();Configure();return 0;}if(m==ParentClosed){CloseModals();PostQuitMessage(0);return 0;}if(m==Request){auto request=endpoint->Take(lp);try{if(request->action=="context"){context=ui::ContextFromValues(request->values);auto next=std::filesystem::path(Wide(request->values.at("dataRoot")));if(!store){root=next;store=std::make_unique<Store>(root/L"business"/Wide(ID));}Configure();}else if(request->action=="prepareClose")endpoint->PreparedClose(*request,CloseModals());else if(request->action=="stop"){SavePlacement();KillTimer(w,1);if(endpoint->Reply(*request))PostQuitMessage(0);}else if(request->action=="open"){Open();endpoint->Reply(*request,{{"state","opened"}});}else if(request->action=="reminders.start"||request->action=="settings"){Configure();endpoint->Reply(*request,{{"state",preferences.background?"running":"idle"}});if(!preferences.background&&!IsWindowVisible(mainWindow))SetTimer(w,99,100,nullptr);}else if(request->action=="settings.result"){if(request->values.at("error")!="")throw Error(request->values.at("error"));Configure();endpoint->Reply(*request,{{"state","saved"}});}else if(request->action=="reminders.pauseToday"||request->action=="reminders.resume"){store->SetMetadata("pausedDay",request->action=="reminders.pauseToday"?Day():"");Refresh();ScheduleNext();endpoint->Reply(*request,{{"state",request->action=="reminders.pauseToday"?"paused":"running"}});}else endpoint->Reject(*request,"unknown_action","Unknown action");}catch(const std::exception&e){endpoint->Reject(*request,"habit_failed",e.what());if(request->action=="settings.result")ErrorMessage(mainWindow,e);}return 0;}}catch(const std::exception&e){KillTimer(w,1);ErrorMessage(mainWindow,e);}return DefWindowProcW(w,m,wp,lp);}
}
void Refresh(){if(mainWindow){SetWindowTextW(mainWindow,Tr(L"习惯提醒",L"Habit reminders").c_str());mainSurface.Theme();ui::UseLightAppIcon(ExeDirectory()/ui::ManifestIcon(manifest,context));ui::ApplyLightAppIcon(mainWindow,context);titleBar.SetAppearance(context);BuildMain();}ThemeModals();if(reminder){if(IsWindowVisible(reminder))ShowReminder(summary?nullptr:&currentReminder,missedRows,true);else popup.Theme();SetWindowTextW(reminder,Tr(L"习惯提醒通知",L"Habit reminder notification").c_str());}}
void PlaySoundChoice(){PlayReminderSound(preferences.soundName);}

void Configure(){if(!store)return;settings=ReadLightAppSettings(root,ID);preferences=Preferences(settings);if(preferences.background)KillTimer(controller,99);if(!preferences.sound)PlaySoundW(nullptr,nullptr,0);Refresh();ScheduleNext();}
void ScheduleNext(){if(scheduling||!store)return;scheduling=true;try{KillTimer(controller,1);double now=double(time(nullptr));if(!preferences.background||!sessionActive){HideReminder();scheduling=false;return;}if(reminder&&IsWindowVisible(reminder)){
    bool keep=!preferences.IsQuiet(now)&&store->Metadata("pausedDay")!=Day(now);
    if(keep&&!summary){
        const auto active=store->Habits();
        keep=std::any_of(active.begin(),active.end(),[](const auto& h){
            return h.id==currentReminder.habit.id&&!h.paused&&!h.archived&&currentReminder.nextAt>=h.effectiveAt;
        });
        if(keep){
            const bool weekly=currentReminder.habit.frequency=="weekly";
            const auto first=weekly?Week(currentReminder.day):currentReminder.day;
            const auto last=weekly?AddDays(first,6):first;
            const auto rows=store->Occurrences(first,last,currentReminder.habit.id);
            const auto current=std::find_if(rows.begin(),rows.end(),[](const auto& o){return o.id==currentReminder.id;});
            keep=current!=rows.end()&&current->status=="pending"&&!Suppressed(*current,rows);
        }
    }
    if(keep){SetTimer(controller,1,30000,nullptr);scheduling=false;return;}
    HideReminder();
}
Schedule schedule(*store,preferences,now);
if(!schedule.due.empty()){auto o=schedule.due.front();store->Update(o.id,"shown");ShowReminder(&o,{});}else if(!schedule.missed.empty()){store->SetMetadata("lastSummary",Number(now));ShowReminder(nullptr,schedule.missed);}double next=Instant(AddDays(Day(),1),"00:00");if(schedule.next)next=std::min(next,schedule.next);if(preferences.quiet){for(auto day:{Day(),AddDays(Day(),1)})for(auto time:{preferences.start,preferences.end}){auto boundary=Instant(day,time);if(boundary>now)next=std::min(next,boundary);}}SetTimer(controller,1,UINT(std::clamp((next-now)*1000.,1000.,double(USER_TIMER_MAXIMUM))),nullptr);scheduling=false;}catch(...){scheduling=false;throw;}}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){using namespace zbox::habitapp;try{if(!NativeEndpoint::Requested())return 1;ComApartment com;INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_DATE_CLASSES};InitCommonControlsEx(&controls);SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);manifest=ReadOwnNativeManifest();RegisterSurface(instance);WNDCLASSW c{};c.hInstance=instance;c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.lpfnWndProc=MainProc;c.lpszClassName=L"zBox.Habit.Main";RegisterClassW(&c);c.lpfnWndProc=ReminderProc;c.style=CS_DROPSHADOW;c.lpszClassName=L"zBox.Habit.Reminder";RegisterClassW(&c);c.style=0;c.lpfnWndProc=ControllerProc;c.lpszClassName=L"zBox.Habit.Controller";RegisterClassW(&c);controller=CreateWindowExW(WS_EX_TOOLWINDOW,c.lpszClassName,L"",WS_POPUP,0,0,0,0,nullptr,nullptr,instance,nullptr);endpoint=std::make_unique<NativeEndpoint>(controller,Request,ParentClosed,manifest);WTSRegisterSessionNotification(controller,NOTIFY_FOR_THIS_SESSION);sessionActive=SessionAvailable();MSG msg{};while(GetMessageW(&msg,nullptr,0,0)>0){if(msg.message==WM_KEYDOWN&&msg.wParam==VK_ESCAPE&&reminder&&IsWindowVisible(reminder)){Dismiss();continue;}if(mainWindow&&IsWindowVisible(mainWindow)&&IsDialogMessageW(mainWindow,&msg))continue;TranslateMessage(&msg);DispatchMessageW(&msg);}KillTimer(controller,1);KillTimer(controller,3);WTSUnRegisterSessionNotification(controller);if(reminder){DestroyWindow(reminder);popup.window=nullptr;}if(mainWindow){DestroyWindow(mainWindow);mainSurface.window=nullptr;}endpoint.reset();store.reset();DestroyWindow(controller);ui::ClearImages();return 0;}catch(const std::exception&e){OutputDebugStringA(e.what());return 1;}}
