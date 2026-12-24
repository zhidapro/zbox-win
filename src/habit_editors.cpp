#include "habit_ui.hpp"
#include <uxtheme.h>
namespace zbox::habitapp {
namespace {
const char* Frequencies[]={"daily","weekdays","days","weekly","interval"};
std::wstring GroupName(const Group& g){if(context.english){if(g.name=="身心健康")return L"Wellbeing";if(g.name=="学习成长")return L"Learning";if(g.name=="生活日常")return L"Everyday";}return Wide(g.name);}
bool Discard(Surface& s){return !s.dirty||!preferences.closeReminder||Confirm(s.window,L"放弃未保存的修改？",L"Discard unsaved changes?",L"尚未保存的内容将丢失。",L"Your unsaved changes will be lost.",L"放弃修改",L"Discard changes");}
std::vector<std::wstring> FrequencyNames(){return {Tr(L"每天",L"Every day"),Tr(L"工作日",L"Weekdays"),Tr(L"指定星期",L"Selected weekdays"),Tr(L"每周若干天",L"Days per week"),Tr(L"间隔天数",L"Every N days")};}
void Header(Surface&s,const std::wstring& title,const std::wstring& subtitle,bool editor=false){
    s.Label(title,24,17,s.width-48,32,editor?type::windowTitle:type::sectionTitle);
    s.Label(subtitle,24,52,s.width-48,32,editor?type::detail:type::caption,ui::Colors(context).secondary,DT_WORDBREAK);
}
}
void EditHabit(Habit draft,bool isNew){
    if(isNew&&context.english){
        draft.name="Drink water";
        draft.note="Take a moment for a glass of water.";
    }
    Surface s;
    s.plain=true;
    s.bodyTop=95;
    s.footer=84;
    const auto groups=store->Groups();
    constexpr int durations[]={0,21,30,100};
    bool customDuration=std::find(std::begin(durations),std::end(durations),draft.duration)==std::end(durations);
    auto read=[&]{
        draft.name=s.Get(100);
        draft.frequency=Frequencies[s.Selected(101)];
        draft.group=groups.at(s.Selected(102)).id;
        draft.goal=s.Selected(104)==0?"amount":"each";
        if(draft.goal=="amount"){
            draft.target=std::stod(s.Get(105));
            draft.increment=std::stod(s.Get(106));
            draft.unit=s.Get(107);
        }
        SYSTEMTIME date{};
        Check(SendMessageW(s.controls.at(108).window,DTM_GETSYSTEMTIME,0,reinterpret_cast<LPARAM>(&date))==GDT_VALID,"Habit start date");
        char iso[16]{};
        sprintf_s(iso,"%04u-%02u-%02u",unsigned(date.wYear),unsigned(date.wMonth),unsigned(date.wDay));
        draft.startDay=iso;
        draft.duration=customDuration?(s.controls.contains(114)?std::stoi(s.Get(114)):std::max(1,draft.duration)):
            durations[std::clamp(s.Selected(109),0,3)];
        draft.reminderMode=s.Selected(110)==0?"times":"interval";
        draft.note=s.Get(111);
        if(s.controls.contains(112))draft.interval=std::stoi(s.Get(112));
        if(s.controls.contains(113))draft.weeklyDays=std::stoi(s.Get(113));
        if(draft.reminderMode=="times"){
            for(size_t i=0;i<draft.times.size();++i)draft.times[i]=s.Get(200+int(i));
        }else{
            for(size_t i=0;i<draft.windows.size();++i){
                const int id=400+int(i)*3;
                draft.windows[i]={s.Get(id),s.Get(id+1),std::stoi(s.Get(id+2))};
            }
        }
    };
    s.layout=[&]{
        s.loading=true;
        s.Clear();
        const auto p=ui::Colors(context);
        constexpr int left=28,right=370,full=664,column=322;
        s.Label(isNew?Tr(L"开始一个小习惯",L"Start a small ritual"):Tr(L"编辑习惯",L"Edit habit"),left,23,full,32,type::windowTitle);
        s.Label(Tr(L"让提醒适应生活，也给自己留一点余地。",L"Make room for a routine that fits your life."),
            left,61,full,24,type::detail,p.secondary);
        int y=98;
        const wchar_t* templateZh[]={L"喝水",L"起立",L"锻炼",L"冥想",L"阅读",L"背单词"};
        const wchar_t* templateEn[]={L"Water",L"Stand",L"Move",L"Calm",L"Read",L"Words"};
        const char* kinds[]={"water","stand","run","meditate","book","words"};
        for(int i=0;i<6;++i){
            s.Btn(10+i,templateZh[i],templateEn[i],left+i*112,y,104,68);
            s.buttons[10+i]={.look=ButtonLook::Template,.selected=draft.kind==kinds[i],.glyph=kinds[i],.style=type::badge};
        }
        y+=82;
        auto label=[&](const wchar_t* zh,const wchar_t* en,int x,int width){
            s.Label(Tr(zh,en),x,y,width,22,type::control,p.secondary);
        };
        label(L"习惯名称",L"Habit name",left,full);
        s.Edit(100,draft.name,left,y+24,full,42,false,40);
        y+=80;
        label(L"重复频率",L"Repeat",left,column);
        label(L"所属分组",L"Group",right,column);
        const int frequency=int(std::find(std::begin(Frequencies),std::end(Frequencies),draft.frequency)-std::begin(Frequencies));
        s.Choice(101,FrequencyNames(),frequency,left,y+24,column,42);
        std::vector<std::wstring> names;
        int groupIndex=0;
        for(size_t i=0;i<groups.size();++i){
            names.push_back(GroupName(groups[i]));
            if(groups[i].id==draft.group)groupIndex=int(i);
        }
        s.Choice(102,names,groupIndex,right,y+24,column,42);
        y+=79;
        if(draft.frequency=="days"){
            const wchar_t* zh[]={L"一",L"二",L"三",L"四",L"五",L"六",L"日"};
            const wchar_t* en[]={L"Mon",L"Tue",L"Wed",L"Thu",L"Fri",L"Sat",L"Sun"};
            for(int i=0;i<7;++i){
                const int day=(i+1)%7+1;
                s.Btn(20+i,zh[i],en[i],left+i*49,y,41,32);
                s.buttons[20+i]={.look=ButtonLook::Soft,.selected=std::find(draft.weekdays.begin(),draft.weekdays.end(),day)!=draft.weekdays.end()};
            }
            y+=46;
        }else if(draft.frequency=="interval"||draft.frequency=="weekly"){
            const bool interval=draft.frequency=="interval";
            label(interval?L"每隔几天":L"每周达标天数",interval?L"Repeat every N days":L"Target days per week",left,column);
            s.Edit(interval?112:113,std::to_string(interval?draft.interval:draft.weeklyDays),left,y+24,120,42,false,3);
            y+=79;
        }
        label(L"目标",L"Goal",left,column);
        label(L"每次默认记录",L"Default check-in amount",right,column);
        const bool each=draft.goal=="each";
        s.Choice(104,{Tr(L"每天完成一定量",L"Daily amount"),Tr(L"每次提醒完成打卡",L"Check in each reminder")},each,left,y+24,column,42);
        auto increment=s.Edit(106,Number(each?1:draft.increment),right,y+24,122,42);
        EnableWindow(increment,!each);
        s.Label(each?Tr(L"次",L"times"):Wide(draft.unit),right+133,y+24,column-133,42,type::caption,p.secondary);
        if(!each){
            s.Edit(105,Number(draft.target),left,y+74,106,42);
            s.Edit(107,draft.unit,left+116,y+74,column-116,42,false,8);
            s.Label(Tr(L"打卡时可以调整本次完成量",L"You can adjust the amount at check-in"),
                right,y+78,column,24,type::caption,p.secondary);
        }
        y+=each?80:130;
        label(L"开始日期",L"Start date",left,column);
        label(L"坚持天数",L"Duration",right,column);
        const auto date=CreateWindowExW(0,DATETIMEPICK_CLASSW,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|DTS_SHORTDATEFORMAT,
            Scale(s.window,left),Scale(s.window,y+24),Scale(s.window,column),Scale(s.window,42),s.ControlParent(y+24),
            reinterpret_cast<HMENU>(INT_PTR(108)),GetModuleHandleW(nullptr),nullptr);
        SYSTEMTIME start{};
        start.wYear=WORD(std::stoi(draft.startDay.substr(0,4)));
        start.wMonth=WORD(std::stoi(draft.startDay.substr(5,2)));
        start.wDay=WORD(std::stoi(draft.startDay.substr(8,2)));
        SendMessageW(date,DTM_SETSYSTEMTIME,GDT_VALID,reinterpret_cast<LPARAM>(&start));
        SendMessageW(date,DTM_SETFORMATW,0,reinterpret_cast<LPARAM>(context.english?L"MMM d, yyyy":L"yyyy/MM/dd"));
        SendMessageW(date,WM_SETFONT,reinterpret_cast<WPARAM>(s.readingFont),TRUE);
        SetWindowTheme(date,ui::IsDark(context)?L"DarkMode_Explorer":L"Explorer",nullptr);
        s.controls[108]={.window=date,.rect={left,y+24,left+column,y+66},.reading=true};
        const int durationChoice=customDuration?4:int(std::find(std::begin(durations),std::end(durations),draft.duration)-std::begin(durations));
        s.Choice(109,{Tr(L"长期坚持",L"Ongoing"),Tr(L"21 天",L"21 days"),Tr(L"30 天",L"30 days"),
            Tr(L"100 天",L"100 days"),Tr(L"自定义",L"Custom")},durationChoice,right,y+24,column,42);
        if(customDuration)s.Edit(114,std::to_string(draft.duration),right,y+74,column,42,false,5);
        y+=customDuration?132:81;
        s.Block(left,y,full,1,p.line);
        y+=16;
        label(L"提醒安排",L"Reminder schedule",left,full);
        s.Choice(110,{Tr(L"指定时间（支持多个）",L"At specific times"),Tr(L"时间段内循环提醒（支持多个）",L"Repeat within time windows")},
            draft.reminderMode=="interval",left,y+24,full,42);
        y+=78;
        if(draft.reminderMode=="times"){
            const int count=int(draft.times.size());
            for(int i=0;i<count;++i){
                const int x=left+(i%4)*168,row=y+(i/4)*44;
                s.Edit(200+i,draft.times[i],x,row,110,34,false,5);
                s.Btn(300+i,L"×",L"×",x+114,row,34,34);
                s.buttons[300+i].look=ButtonLook::Link;
            }
            y+=((count+3)/4)*44;
            s.Btn(50,L"添加时间",L"Add time",left,y,132,32);
            s.buttons[50].icon=L"plus";
            y+=45;
        }else{
            label(L"分段安排",L"Time windows",left,column);
            s.Btn(51,L"添加时间段",L"Add time window",right+150,y,172,30);
            s.buttons[51].icon=L"plus";
            y+=39;
            for(size_t i=0;i<draft.windows.size();++i){
                const auto& entry=draft.windows[i];
                const int id=400+int(i)*3;
                s.Block(left,y,full,54,p.canvas,9);
                s.Label(std::to_wstring(i+1),left+10,y+8,30,38,type::badge,p.secondary);
                s.Edit(id,entry.start,left+44,y+8,120,38,false,5);
                s.Label(L"–",left+172,y+8,20,38,type::caption,p.secondary);
                s.Edit(id+1,entry.end,left+198,y+8,120,38,false,5);
                s.Label(Tr(L"每",L"Every"),left+330,y+8,42,38,type::caption,p.secondary);
                s.Edit(id+2,std::to_string(entry.minutes),left+374,y+8,82,38,false,3);
                s.Label(Tr(L"分钟",L"min"),left+469,y+8,64,38,type::caption,p.secondary);
                s.Btn(600+int(i),L"×",L"×",left+610,y+10,36,34);
                s.buttons[600+int(i)].background=p.canvas;
                y+=64;
            }
            s.Label(Tr(L"时间段不能重叠或跨日，每天最多 48 个提醒。",L"Windows cannot overlap or cross midnight; up to 48 reminders per day."),
                left,y,full,26,type::caption,p.secondary,DT_WORDBREAK);
            y+=38;
        }
        label(L"提醒时对自己说",L"A little encouragement",left,full);
        s.Edit(111,draft.note,left,y+24,full,64,true,160);
        s.contentHeight=y+106;
        s.Btn(2,L"取消",L"Cancel",416,31,132,40,false,true);
        s.Btn(1,L"保存习惯",L"Save habit",560,31,132,40,true,true);
        s.loading=false;
        s.Arrange();
    };
    auto validate=[&]{
        s.invalid.clear();
        s.footerError.clear();
        try{
            read();
            auto candidate=draft;
            candidate.times=candidate.Times();
            candidate.Validate();
        }catch(const std::exception& error){
            const auto text=Wide(error.what());
            const auto split=text.find(L" / ");
            s.footerError=split==text.npos?Tr(L"请检查数字、日期与提醒时间。",L"Check numbers, dates and reminder times."):
                (context.english?text.substr(split+3):text.substr(0,split));
            for(const auto& [id,control]:s.controls)
                if((id>=200&&id<248)||(id>=400&&id<544))s.invalid.insert(id);
        }
        EnableWindow(s.controls.at(1).window,s.footerError.empty());
        InvalidateRect(s.window,nullptr,FALSE);
        InvalidateRect(s.bodyViewport,nullptr,FALSE);
    };
    s.canClose=[&]{return Discard(s);};
    s.command=[&](int id,int notification){
        if(notification==EN_CHANGE||notification==DTN_DATETIMECHANGE){s.dirty=true;validate();return;}
        if(id==2){s.Close();return;}
        if(id==1){read();draft.Validate();store->Save(draft);s.accepted=true;s.dirty=false;s.Close();return;}
        if(id>=10&&id<16){
            try{read();}catch(const std::exception&){/* The selected template replaces invalid template fields. */}
            auto next=Template(id-10);
            next.id=draft.id;next.startDay=draft.startDay;next.revision=draft.revision;
            next.archived=draft.archived;next.paused=draft.paused;next.effectiveAt=draft.effectiveAt;
            draft=std::move(next);
            customDuration=false;
            if(context.english){
                const char* names[]={"Drink water","Stand and stretch","Move a little","Ten mindful minutes","Read a few pages","Learn new words"};
                draft.name=names[id-10];draft.note="Take a little time for yourself.";
                draft.unit=id==10?"ml":id==11?"times":id==15?"words":"min";
            }
        }else if(notification==CBN_SELCHANGE){
            const auto selection=s.Selected(id);
            if(id==101){
                const auto previous=std::find(std::begin(Frequencies),std::end(Frequencies),draft.frequency)-std::begin(Frequencies);
                SendMessageW(s.controls.at(id).window,CB_SETCURSEL,previous,0);
            }
            if(id==104)SendMessageW(s.controls.at(id).window,CB_SETCURSEL,draft.goal=="each",0);
            if(id==110)SendMessageW(s.controls.at(id).window,CB_SETCURSEL,draft.reminderMode=="interval",0);
            read();
            if(id==101)draft.frequency=Frequencies[selection];
            if(id==104)draft.goal=selection?"each":"amount";
            if(id==109){customDuration=selection==4;if(customDuration)draft.duration=std::max(1,draft.duration);else draft.duration=durations[selection];}
            if(id==110)draft.reminderMode=selection?"interval":"times";
        }else if(id>=20&&id<27){
            read();
            const int day=(id-19)%7+1;
            const auto found=std::find(draft.weekdays.begin(),draft.weekdays.end(),day);
            if(found==draft.weekdays.end())draft.weekdays.push_back(day);
            else draft.weekdays.erase(found);
        }else if(id==50||id==51||(id>=300&&id<348)||(id>=600&&id<648)){
            read();
            if(id==50){
                if(draft.times.size()>=48)throw Error("每天最多 48 次。 / At most 48 times per day.");
                int minute=9*60;
                std::string next;
                do {
                    char time[8]{};
                    sprintf_s(time,"%02d:%02d",minute/60,minute%60);
                    next=time;++minute;
                }while(minute<1440&&std::find(draft.times.begin(),draft.times.end(),next)!=draft.times.end());
                draft.times.push_back(next);
            }else if(id==51){
                if(draft.windows.size()>=48)throw Error("最多 48 个时间段。 / At most 48 time windows.");
                draft.windows.push_back({"19:00","20:00",60});
            }else if(id>=600)draft.windows.erase(draft.windows.begin()+id-600);
            else draft.times.erase(draft.times.begin()+id-300);
        }else return;
        s.dirty=true;
        s.layout();
        validate();
    };
    s.retranslate=[&]{
        std::map<int,std::string> raw;
        for(const auto& [id,control]:s.controls){
            wchar_t type[32]{};
            GetClassNameW(control.window,type,ARRAYSIZE(type));
            if(_wcsicmp(type,L"EDIT")==0)raw[id]=s.Get(id);
        }
        const bool dirty=s.dirty;
        try{read();}catch(const std::exception&){}
        s.layout();
        s.loading=true;
        for(const auto& [id,value]:raw)if(s.controls.contains(id))s.Set(id,value);
        s.loading=false;
        s.dirty=dirty;
        validate();
    };
    const bool first=store->Habits().empty();
    if(RunModal(s,L"新建 / 编辑习惯",L"New / edit habit",720,880)){
        Refresh();
        ScheduleNext();
        if(first&&!preferences.background&&Confirm(mainWindow,L"开启后台提醒？",L"Enable background reminders?",
            L"关闭习惯窗口后，仍按计划提醒你。也可以稍后在设置中开启。",
            L"Receive scheduled reminders after closing this window. You can enable this later in settings.",L"开启提醒",L"Enable reminders"))
            endpoint->PatchSettings({{"backgroundReminders","true"}});
    }
}
void EditRecord(Occurrence row){
    Surface s;
    s.plain=true;
    s.bodyTop=88;
    s.footer=72;
    s.canClose=[&]{return Discard(s);};
    const auto day=store->Occurrences(row.day,row.day);
    const bool each=row.habit.goal=="each";
    double progress=0;
    for(const auto& item:day)
        if(item.status=="completed"&&row.habit.Shares(item.habit))progress+=each?1:item.amount;
    s.layout=[&]{
        const auto p=ui::Colors(context);
        s.Glyph(row.habit.kind,24,24,48);
        s.Label(Wide(row.habit.name),84,22,372,30,type::sectionTitle,CLR_INVALID,DT_LEFT|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
        s.Label(Wide(row.day)+L" · "+Wide(row.time),84,53,372,24,type::caption,p.secondary);
        s.Block(24,96,432,75,p.canvas,9);
        const std::wstring labels[]={Tr(L"当日累计",L"Daily total"),Tr(L"当日目标",L"Daily goal"),Tr(L"延后次数",L"Snoozes")};
        const std::wstring values[]={Wide(Number(progress)),Wide(Number(each?double(row.habit.times.size()):row.habit.target)),
            std::to_wstring(row.snoozes)};
        for(int i=0;i<3;++i){
            const int x=38+i*136;
            s.Label(labels[i],x,105,124,20,type::caption,p.secondary);
            s.Label(values[i],x,127,124,34,{22,FW_SEMIBOLD});
        }
        s.Label(Tr(L"本次完成量",L"Amount this time"),24,184,432,24,type::control,p.secondary);
        s.Edit(100,Number(row.status=="completed"?row.amount:row.habit.increment),24,214,280,40);
        s.Label(Wide(row.habit.unit),318,214,138,40,type::caption,p.secondary);
        s.Label(Tr(L"打卡日志（可选）",L"A note (optional)"),24,270,432,24,type::control,p.secondary);
        s.Edit(101,row.note,24,301,432,112,true,4000);
        s.Btn(2,L"返回",L"Back",24,18,88,34,false,true);
        s.Btn(3,row.status=="pending"?L"忽略本次":L"撤销处理",row.status=="pending"?L"Skip this time":L"Undo",
            192,18,126,34,false,true);
        s.Btn(1,L"保存记录",L"Save log",330,18,126,34,true,true);
        EnableWindow(s.controls[1].window,row.day<=Day());
        s.contentHeight=433;
    };
    s.command=[&](int id,int notification){
        if(notification==EN_CHANGE){s.dirty=true;return;}
        if(id==2){s.Close();return;}
        if(id==1)store->Update(row.id,"complete",std::stod(s.Get(100)),s.Get(101));
        else if(id==3)store->Update(row.id,row.status=="pending"?"ignore":"undo");
        else return;
        s.dirty=false;s.accepted=true;s.Close();
    };
    s.retranslate=[&]{
        auto amount=s.Get(100),note=s.Get(101);
        s.Clear();s.layout();s.Set(100,amount);s.Set(101,note);
    };
    if(RunModal(s,L"记录详情",L"Record details",480,505)){Refresh();ScheduleNext();}
}
void StatisticsDetails(std::vector<Occurrence>  rows,std::wstring title){Surface s;s.footer=72;s.layout=[&]{Header(s,title,Tr(L"点击记录查看或修改。",L"Select a record to view or edit."));int y=98;for(size_t i=0;i<rows.size();++i){auto&o=rows[i];s.Card(24,y,552,76);s.Glyph(o.habit.kind,40,y+23,28);s.Label(Wide(o.day+"  "+o.time+"  "+o.habit.name),84,y+10,372,26,type::rowTitle,CLR_INVALID,DT_LEFT|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);s.Label(o.status=="completed"?Tr(L"已完成",L"Completed"):o.status=="ignored"?Tr(L"已忽略",L"Skipped"):Tr(L"待完成",L"Pending"),84,y+40,372,20,type::caption,ui::Colors(context).secondary);s.Btn(100+int(i),L"详情",L"Details",470,y+22,90);y+=88;}if(rows.empty())s.Label(Tr(L"这一天还没有记录",L"No records for this day"),24,120,552,80,type::headline);s.contentHeight=y+24;s.Btn(2,L"关闭",L"Close",444,20,132,32,false,true);};s.command=[&](int id,int){if(id==2)s.Close();else if(id>=100&&size_t(id-100)<rows.size()){EditRecord(rows[id-100]);s.Close();}};s.retranslate=[&]{s.Clear();s.layout();};RunModal(s,L"统计明细",L"Statistics details",600,700);}
void HabitDetails(Habit h){
    const auto today=Day();
    auto rows=store->Occurrences("0001-01-01",today,h.id);
    std::map<std::string,double> totals;
    std::map<std::string,int> counts;
    for(const auto& o:rows)if(o.status=="completed"&&o.habit.Shares(h)){
        totals[o.day]+=o.amount;
        counts[o.day]++;
    }
    std::set<std::string> met;
    for(const auto& [day,count]:counts)
        if(h.goal=="each"?count>=int(h.times.size()):totals[day]>=h.target)met.insert(day);
    const int streak=CurrentStreak(h,met,today);
    double totalAmount=0;
    for(const auto& [day,amount]:totals)totalAmount+=amount;
    if(rows.size()>100)rows.erase(rows.begin(),rows.end()-100);
    Surface s;s.footer=118;s.layout=[&]{Header(s,Wide(h.name),Wide(h.startDay)+Tr(L" 开始",L" started"));s.Card(24,96,492,92);s.Label(std::to_wstring(streak)+Tr(L" 天连续",L" day streak"),42,112,150,50,{18,FW_SEMIBOLD});s.Label(std::to_wstring(met.size())+Tr(L" 天达标",L" days met"),208,112,150,50,{18,FW_SEMIBOLD});s.Label(Tr(L"总完成量",L"Total amount"),374,106,130,22,type::caption,ui::Colors(context).secondary);s.Label(Wide(Number(totalAmount)),374,130,130,36,{18,FW_SEMIBOLD});int y=210;s.Label(Tr(L"最近 100 条记录",L"Latest 100 records"),24,y,492,24,type::headline);y+=38;for(size_t i=0;i<rows.size();++i){auto&o=rows[i];s.Label(Wide(o.day+"  "+o.time),24,y,230,34,type::body);s.Label(o.status=="completed"?Wide(Number(o.amount)+" "+o.habit.unit):o.status=="ignored"?Tr(L"已忽略",L"Skipped"):Tr(L"待完成",L"Pending"),270,y,130,34,type::body);s.Btn(100+int(i),L"详情",L"Details",420,y,96);y+=44;}s.contentHeight=y+16;s.Btn(3,h.paused?L"恢复提醒":L"暂停提醒",h.paused?L"Resume":L"Pause",24,14,148,32,false,true);s.Btn(4,h.archived?L"取消归档":L"归档习惯",h.archived?L"Unarchive":L"Archive",186,14,148,32,false,true);s.Btn(5,L"删除习惯",L"Delete habit",348,14,168,32,false,true);s.Btn(2,L"关闭",L"Close",384,66,132,32,false,true);};s.command=[&](int id,int){if(id==2)s.Close();if(id==3||id==4){if(id==4&&!Confirm(s.window,L"更改归档状态？",L"Change archive status?",L"历史记录保留，归档期间停止提醒。",L"History is kept. Archived habits send no reminders.",L"确定更改",L"Apply change"))return;auto next=h;if(id==3)next.paused=!next.paused;else next.archived=!next.archived;store->Save(next);s.Close();}if(id==5&&Confirm(s.window,L"删除这个习惯？",L"Delete this habit?",L"该习惯和全部历史记录将被永久删除。",L"This permanently deletes the habit and all of its history.",L"删除",L"Delete")){store->Remove(h.id);s.Close();}if(id>=100&&size_t(id-100)<rows.size()){EditRecord(rows[id-100]);s.Close();}};s.retranslate=[&]{s.Clear();s.layout();};RunModal(s,L"习惯详情",L"Habit details",540,750);Refresh();ScheduleNext();}
void ManageGroups(){
    auto draft=store->Groups();
    const auto habits=store->Habits();
    std::vector<std::pair<size_t,Group>> removed;
    std::string newName;
    Surface s;
    s.plain=true;
    s.bodyTop=94;
    s.footer=76;
    s.canClose=[&]{return Discard(s);};
    auto read=[&]{
        for(size_t i=0;i<draft.size();++i)
            if(draft[i].id!="life")draft[i].name=s.Get(100+int(i));
        newName=s.Get(90);
    };
    auto add=[&]{
        auto name=Wide(newName);
        const auto start=name.find_first_not_of(L" \r\n\t");
        if(!name.empty()&&start!=name.npos){
            name=name.substr(start,name.find_last_not_of(L" \r\n\t")-start+1);
            draft.push_back({NewID(),Utf8(name)});
            newName.clear();
        }
    };
    s.layout=[&]{
        s.loading=true;
        s.Clear();
        const auto p=ui::Colors(context);
        Header(s,Tr(L"管理分组",L"Manage groups"),
            Tr(L"按生活节奏整理习惯，修改完成后统一保存。",L"Organize your routines, then save your changes together."),true);
        int y=98;
        s.Label(Tr(L"当前分组",L"Your groups")+L" · "+std::to_wstring(draft.size()),28,y,540,24,type::rowTitle);
        y+=33;
        for(size_t i=0;i<draft.size();++i){
            const auto& group=draft[i];
            const bool protectedGroup=group.id=="life";
            const auto count=std::count_if(habits.begin(),habits.end(),[&](const auto& habit){return habit.group==group.id;});
            s.Block(28,y,584,58,p.canvas,10);
            s.Block(39,y+11,36,36,p.soft,9);
            s.Btn(700+int(i),L"",L"",42,y+14,30,30);
            s.buttons[700+int(i)]={.look=ButtonLook::Link,.icon=L"grid",.ink=p.accent,.background=p.soft};
            EnableWindow(s.controls.at(700+int(i)).window,FALSE);
            s.Edit(100+int(i),group.name,85,y+9,386,40,false,20);
            EnableWindow(s.controls.at(100+int(i)).window,!protectedGroup);
            s.Label(std::to_wstring(count)+Tr(L" 个习惯",count==1?L" habit":L" habits"),481,y+9,80,40,type::caption,p.secondary);
            s.Btn(200+int(i),protectedGroup?L"保留分组":L"删除分组",protectedGroup?L"Protected group":L"Remove group",570,y+13,32,32);
            s.buttons[200+int(i)]={.iconOnly=true,.icon=protectedGroup?L"lock":L"trash",.background=p.canvas};
            EnableWindow(s.controls.at(200+int(i)).window,!protectedGroup);
            y+=68;
        }
        if(!removed.empty()){
            s.Block(28,y,584,42,p.soft,9);
            s.Label(Tr(L"移除将在保存后生效。",L"Removal takes effect when saved."),40,y,442,42,type::caption);
            s.Btn(4,L"撤销",L"Undo",520,y+5,78,32);
            s.buttons[4]={.look=ButtonLook::Link,.background=p.soft};
            y+=54;
        }
        s.Label(Tr(L"删除分组后，习惯会移入「生活日常」，打卡记录保留。",
            L"Habits in removed groups move to Everyday. Check-in history is kept."),28,y,584,38,type::caption,p.secondary,DT_WORDBREAK);
        y+=43;
        s.Block(28,y,584,1,p.line);
        y+=13;
        s.Label(Tr(L"新建分组",L"New group"),28,y,460,23,type::control,p.secondary);
        auto edit=s.Edit(90,newName,28,y+28,460,42,false,20);
        SendMessageW(edit,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(Tr(L"输入分组名称",L"Enter a group name").c_str()));
        s.Btn(3,L"添加",L"Add",502,y+28,110,42);
        s.buttons[3].icon=L"plus";
        s.contentHeight=y+92;
        s.Btn(2,L"取消",L"Cancel",344,18,128,40,false,true);
        s.Btn(1,L"保存更改",L"Save changes",484,18,128,40,true,true);
        s.loading=false;
        s.Arrange();
    };
    s.command=[&](int id,int notification){
        if(notification==EN_CHANGE){s.dirty=true;return;}
        if(id==2){s.Close();return;}
        read();
        if(id==1){
            add();
            store->SaveGroups(draft);
            s.dirty=false;s.accepted=true;s.Close();
            return;
        }
        if(id==3)add();
        else if(id==4&&!removed.empty()){
            const auto& [index,group]=removed.back();
            draft.insert(draft.begin()+std::min(index,draft.size()),group);
            removed.pop_back();
        }else if(id>=200&&size_t(id-200)<draft.size()&&draft[id-200].id!="life"){
            const auto index=size_t(id-200);
            removed.emplace_back(index,draft[index]);
            draft.erase(draft.begin()+index);
        }else return;
        s.dirty=true;
        s.layout();
    };
    s.retranslate=[&]{read();s.layout();};
    if(RunModal(s,L"管理分组",L"Manage groups",640,600))Refresh();
}
}
