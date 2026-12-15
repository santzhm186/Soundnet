#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <limits>
#include <map>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include "../platform/NodeCatalog.hpp"
#include "../platform/NodeSpec.hpp"
#include "../platform/windows/WindowsStudio.hpp"

#ifdef _MSC_VER
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#endif

namespace {

constexpr wchar_t kWindowClass[] = L"SoundnetStudioWindow";
constexpr int kSearch = 1001;
constexpr int kPalette = 1002;
constexpr int kStatus = 1003;
constexpr int kNew = 1101;
constexpr int kOpen = 1102;
constexpr int kSave = 1103;
constexpr int kPlay = 1104;
constexpr int kStop = 1105;
constexpr int kPanic = 1106;
constexpr int kSaveAs = 1107;
constexpr int kUndo = 1108;
constexpr int kRedo = 1109;
constexpr int kScroll = 1110;
constexpr int kFit = 1111;
constexpr int kFieldStart = 3000;
constexpr UINT_PTR kTimer = 1;
constexpr int kLeftWidth = 226;
constexpr int kRightWidth = 306;
constexpr int kToolbarHeight = 42;
constexpr double kMinZoom = .125;
constexpr int kCardWidth = 176;

std::wstring wide(std::string_view value) {
    if(value.empty()) return {};
    const int size=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),nullptr,0);
    if(size<=0) return L"?";
    std::wstring result(size,L'\0');
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value.data(),int(value.size()),result.data(),size);
    return result;
}

std::string narrow(std::wstring_view value) {
    if(value.empty()) return {};
    const int size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),int(value.size()),nullptr,0,nullptr,nullptr);
    if(size<=0) return {};
    std::string result(size,'\0');
    WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value.data(),int(value.size()),result.data(),size,nullptr,nullptr);
    return result;
}

std::wstring nodeTitle(const tri::NodeSpec& spec) {
    std::wstring result=wide(spec.title?spec.title:spec.key);
    if(spec.category&&*spec.category) {
        result+=L"  ·  ";
        result+=wide(spec.category);
    }
    return result;
}

// Accept local JSON files only. Raw device names, alternate streams and
// network shares must not be opened via the shell entry points.
bool localProject(std::filesystem::path& path) {
    if(path.empty() || _wcsicmp(path.extension().c_str(),L".json")!=0) return false;
    std::error_code error;
    auto full=std::filesystem::absolute(path,error).lexically_normal();
    if(error || full.root_name().native().size()!=2 ||
       full.relative_path().native().find(L':')!=std::wstring::npos) return false;
    switch(GetDriveTypeW(full.root_path().c_str())) {
        case DRIVE_FIXED: case DRIVE_REMOVABLE: case DRIVE_RAMDISK: case DRIVE_CDROM: break;
        default: return false;
    }
    if(!std::filesystem::is_regular_file(full,error)) return false;
    path=std::move(full);
    return true;
}

std::filesystem::path droppedProject(HDROP drop) {
    std::wstring path;
    if(DragQueryFileW(drop,0xffffffff,nullptr,0)==1) {
        const UINT size=DragQueryFileW(drop,0,nullptr,0);
        path.resize(size+1);
        path.resize(DragQueryFileW(drop,0,path.data(),size+1));
    }
    DragFinish(drop);
    return path;
}

struct PortHit {
    tri::InstanceID node=0;
    std::string id;
    bool output=false;
    explicit operator bool() const { return node!=0 && !id.empty(); }
};

struct InspectorField {
    HWND label=nullptr,edit=nullptr;
    int parameter=-1;
    std::string textID;
    bool choices=false,multiline=false;
    std::wstring initial;
};

class StudioWindow {
    HINSTANCE instance_{};
    HWND window_=nullptr;
    HWND search_=nullptr,palette_=nullptr,status_=nullptr;
    HWND newButton_=nullptr,openButton_=nullptr,saveButton_=nullptr,saveAsButton_=nullptr;
    HWND playButton_=nullptr,stopButton_=nullptr,panicButton_=nullptr;
    HWND undoButton_=nullptr,redoButton_=nullptr,fitButton_=nullptr,inspectorTitle_=nullptr,scroll_=nullptr;
    std::vector<InspectorField> fields_;
    int firstField_=0;
    tri::win32::WindowsStudio studio_;
    PortHit cableStart_{};
    POINT mouse_{},anchor_{};
    bool panning_=false;
    tri::InstanceID movingNode_=0;
    UINT dpi_=96;
    HFONT font_=nullptr;
    double zoom_=1.,panX_=0,panY_=0;
    std::wstring statusText_=L"就绪";

    int px(int n) const {return MulDiv(n,dpi_,96);}
    double scale() const {return zoom_*dpi_/96.;}
    int scaled(int n) const {return int(std::round(n*scale()));}

    static StudioWindow* self(HWND hwnd) {
        return reinterpret_cast<StudioWindow*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    }
    static LRESULT CALLBACK windowProc(HWND hwnd,UINT message,WPARAM wParam,LPARAM lParam) {
        StudioWindow* object=self(hwnd);
        if(message==WM_NCCREATE) {
            auto* create=reinterpret_cast<CREATESTRUCTW*>(lParam);
            object=static_cast<StudioWindow*>(create->lpCreateParams);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(object));
            object->window_=hwnd;
        }
        return object?object->handle(message,wParam,lParam):DefWindowProcW(hwnd,message,wParam,lParam);
    }

    RECT canvasRect() const {
        RECT rect{};
        GetClientRect(window_,&rect);
        rect.left=px(kLeftWidth);
        rect.top=px(kToolbarHeight);
        rect.right=std::max<LONG>(rect.left+px(80),rect.right-px(kRightWidth));
        rect.bottom=std::max<LONG>(rect.top+px(80),rect.bottom-px(26));
        return rect;
    }

    POINT worldToScreen(double x,double y) const {
        const RECT rect=canvasRect();
        return {rect.left+px(18)+LONG(std::round((x+panX_)*scale())),
                rect.top+px(18)+LONG(std::round((y+panY_)*scale()))};
    }

    const tri::GraphNode* node(tri::InstanceID id) const {
        for(const auto& item:studio_.graph().nodes) if(item.id==id) return &item;
        return nullptr;
    }
    static int cardHeight(const tri::GraphNode& item) {
        const auto* spec=tri::nodeSpec(item.type);
        const int ports=spec?std::max(int(spec->inputs.size()),int(spec->outputs.size())):1;
        return 38+std::max(1,ports)*22;
    }

    RECT nodeRect(const tri::GraphNode& item) const {
        POINT top=worldToScreen(item.x,item.y);
        if(item.id==movingNode_) {
            top.x+=mouse_.x-anchor_.x;
            top.y+=mouse_.y-anchor_.y;
        }
        return {top.x,top.y,top.x+scaled(kCardWidth),top.y+scaled(cardHeight(item))};
    }

    void fitCanvas() {
        const auto& nodes=studio_.graph().nodes;
        zoom_=1.;panX_=panY_=0;
        if(!nodes.empty()) {
            double left=nodes.front().x,right=left,top=nodes.front().y,bottom=top;
            for(const auto& item:nodes) {
                left=std::min(left,double(item.x));
                top=std::min(top,double(item.y));
                right=std::max(right,double(item.x)+kCardWidth);
                bottom=std::max(bottom,double(item.y)+cardHeight(item));
            }
            const auto rect=canvasRect();
            const double width=rect.right-rect.left-px(36);
            const double height=rect.bottom-rect.top-px(62);
            const double fit=std::min(width/(right-left),height/(bottom-top));
            zoom_=std::clamp(fit*96./dpi_,kMinZoom,1.);
            panX_=(width/scale()-right-left)/2;
            panY_=(height/scale()-bottom-top)/2;
        }
        invalidateCanvas();
    }

    POINT portPoint(const tri::GraphNode& item,bool input,int index) const {
        const RECT rect=nodeRect(item);
        return {input?rect.left:rect.right,rect.top+scaled(40+index*22)};
    }

    POINT portPoint(const tri::GraphNode& item,bool input,std::string_view id) const {
        const int index=tri::nodePortIndex(item.type,input,std::string(id).c_str());
        return portPoint(item,input,index<0?0:index);
    }

    PortHit portAt(POINT point) const {
        const int radius=std::max(px(4),scaled(9));
        for(auto it=studio_.graph().nodes.rbegin();it!=studio_.graph().nodes.rend();++it) {
            const auto* spec=tri::nodeSpec(it->type);
            if(!spec) continue;
            for(size_t i=0;i<spec->inputs.size();++i) {
                const POINT p=portPoint(*it,true,int(i));
                if(std::abs(p.x-point.x)<=radius && std::abs(p.y-point.y)<=radius)
                    return {it->id,spec->inputs[i].id,false};
            }
            for(size_t i=0;i<spec->outputs.size();++i) {
                const POINT p=portPoint(*it,false,int(i));
                if(std::abs(p.x-point.x)<=radius && std::abs(p.y-point.y)<=radius)
                    return {it->id,spec->outputs[i].id,true};
            }
        }
        return {};
    }

    tri::InstanceID nodeAt(POINT point) const {
        for(auto it=studio_.graph().nodes.rbegin();it!=studio_.graph().nodes.rend();++it) {
            RECT rect=nodeRect(*it);
            if(PtInRect(&rect,point)) return it->id;
        }
        return 0;
    }

    void invalidateCanvas() const {
        const RECT rect=canvasRect();
        InvalidateRect(window_,&rect,FALSE);
    }

    void refreshTitle() {
        const auto name=studio_.path().empty()?L"未命名工程":studio_.path().filename().wstring();
        const auto title=(studio_.dirty()?L"* ":L"")+name+L" — Soundnet Studio";
        SetWindowTextW(window_,title.c_str());
        EnableWindow(undoButton_,studio_.canUndo());
        EnableWindow(redoButton_,studio_.canRedo());
#ifdef SOUNDNET_HAS_WASAPI
        EnableWindow(playButton_,!studio_.playing());
#else
        EnableWindow(playButton_,FALSE);
#endif
        EnableWindow(stopButton_,studio_.playing());
        EnableWindow(panicButton_,studio_.playing());
    }

    void setStatus(std::string_view message,bool error=false) {
        refreshTitle();
        statusText_=wide(message);
        if(statusText_.empty()) statusText_=error?L"发生错误":L"就绪";
        if(status_) SetWindowTextW(status_,statusText_.c_str());
        if(error && IsWindowVisible(window_)) MessageBoxW(window_,statusText_.c_str(),L"Soundnet",MB_OK|MB_ICONERROR);
    }

    void refreshPalette() {
        if(!palette_) return;
        wchar_t query[256]{};
        GetWindowTextW(search_,query,256);
        const auto matches=[&](const std::wstring& value) {
            return !query[0] || FindStringOrdinal(FIND_FROMSTART,value.data(),int(value.size()),query,-1,TRUE)>=0;
        };
        SendMessageW(palette_,LB_RESETCONTENT,0,0);
        for(int type:tri::nodeCatalog()) {
            const auto* spec=tri::nodeSpec(type);
            if(!spec||!spec->visible||!spec->instantiable||spec->environmentRole!=tri::EnvironmentRole::None) continue;
            const std::wstring title=nodeTitle(*spec);
            const std::wstring key=wide(spec->key?spec->key:"");
            if(!matches(title) && !matches(key)) continue;
            const LRESULT index=SendMessageW(palette_,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(title.c_str()));
            SendMessageW(palette_,LB_SETITEMDATA,index,static_cast<LPARAM>(type));
        }
    }

    void applyFont(HWND control) const {
        SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(font_),TRUE);
    }

    void updateFont() {
        dpi_=GetDpiForWindow(window_);
        HFONT previous=font_;
        font_=CreateFontW(-px(14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
        for(HWND control:{newButton_,openButton_,saveButton_,saveAsButton_,playButton_,stopButton_,panicButton_,
                          undoButton_,redoButton_,fitButton_,search_,palette_,status_,inspectorTitle_}) applyFont(control);
        for(const auto& field:fields_) {applyFont(field.label);applyFont(field.edit);}
        if(previous) DeleteObject(previous);
    }

    void layoutInspector() {
        const auto rect=canvasRect();
        const int x=rect.right+px(12);
        MoveWindow(inspectorTitle_,x,rect.top+px(10),px(kRightWidth-24),px(24),TRUE);
        const int top=rect.top+px(46);
        // Scroll in whole rows so text fields never overlap the toolbar or status bar.
        int firstOnLastPage=int(fields_.size());
        int available=rect.bottom-top;
        while(firstOnLastPage>0) {
            available-=px(fields_[firstOnLastPage-1].multiline?88:34);
            if(available<0) break;
            --firstOnLastPage;
        }
        firstField_=std::clamp(firstField_,0,firstOnLastPage);
        ShowWindow(scroll_,firstOnLastPage?SW_SHOWNA:SW_HIDE);
        MoveWindow(scroll_,x+px(kRightWidth-32),top,px(18),rect.bottom-top,TRUE);
        SetScrollRange(scroll_,SB_CTL,0,firstOnLastPage,TRUE);
        SetScrollPos(scroll_,SB_CTL,firstField_,TRUE);
        const int width=px(kRightWidth-(firstOnLastPage?50:26));
        int y=top;
        for(int i=0;i<int(fields_.size());++i) {
            const auto& field=fields_[i];
            const int height=px(field.multiline?88:34);
            const bool visible=i>=firstField_ && y+height<=rect.bottom;
            if(visible) {
                const int labelWidth=field.textID.empty()?width-px(122):px(83);
                MoveWindow(field.label,x,y+px(3),labelWidth-px(4),px(26),TRUE);
                MoveWindow(field.edit,x+labelWidth,y,width-labelWidth,
                           field.choices?px(250):height-px(8),TRUE);
            }
            ShowWindow(field.label,visible?SW_SHOWNA:SW_HIDE);
            ShowWindow(field.edit,visible?SW_SHOWNA:SW_HIDE);
            if(i>=firstField_) y+=height;
        }
    }

    void addField(const std::wstring& label,InspectorField field,bool readOnly=false) {
        field.label=CreateWindowW(L"STATIC",label.c_str(),WS_CHILD|SS_LEFT|SS_ENDELLIPSIS|SS_NOPREFIX,
                                 0,0,0,0,window_,nullptr,instance_,nullptr);
        DWORD style=WS_CHILD|WS_TABSTOP;
        if(field.choices) style|=CBS_DROPDOWNLIST|WS_VSCROLL;
        else {
            style|=field.multiline?ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL|ES_WANTRETURN:ES_AUTOHSCROLL;
            if(readOnly) style|=ES_READONLY;
        }
        field.edit=CreateWindowExW(field.choices?0:WS_EX_CLIENTEDGE,field.choices?L"COMBOBOX":L"EDIT",
            field.initial.c_str(),style,0,0,0,0,window_,HMENU(INT_PTR(kFieldStart+fields_.size())),instance_,nullptr);
        applyFont(field.label);
        applyFont(field.edit);
        if(field.choices) {
            const auto* param=tri::paramSpec(field.parameter);
            for(int i=0;i<param->optionCount;++i) {
                const auto option=wide(param->options[i]);
                SendMessageW(field.edit,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(option.c_str()));
            }
            SendMessageW(field.edit,CB_SETCURSEL,int(tri::graphParamValue(*node(studio_.selected()),field.parameter)),0);
        } else {
            SendMessageW(field.edit,EM_SETLIMITTEXT,field.textID.empty()?96:256*1024,0);
        }
        fields_.push_back(std::move(field));
    }

    void refreshInspector() {
        auto previous=std::move(fields_);
        fields_.clear();
        for(const auto& field:previous) {DestroyWindow(field.label);DestroyWindow(field.edit);}
        firstField_=0;
        const auto* item=node(studio_.selected());
        const auto* spec=item && !item->unavailable?tri::nodeSpec(item->type):nullptr;
        const auto title=spec?wide(spec->title):item?L"不可用 · "+wide(item->key):L"选择节点以编辑参数";
        SetWindowTextW(inspectorTitle_,title.c_str());
        if(spec) {
            for(int id:spec->params) {
                const auto* param=tri::nodeParamSpec(item->type,id);
                if(!param || !param->info || param->hidden || id==spec->triggerParameter) continue;
                const auto& info=*param->info;
                InspectorField field;
                field.parameter=id;
                field.choices=param->options&&param->optionCount;
                wchar_t value[64]{};
                swprintf_s(value,L"%.7g",double(tri::graphParamValue(*item,id)));
                field.initial=value;
                auto label=wide(info.name?info.name:param->key);
                if(info.unit && *info.unit) label+=L" · "+wide(info.unit);
                addField(label,std::move(field),info.min==info.max);
            }
            for(const auto& text:spec->texts) {
                if(text.hidden) continue;
                InspectorField field;
                field.textID=text.id;
                field.multiline=text.multiline;
                const auto found=item->texts.find(text.id);
                auto value=found!=item->texts.end()?found->second:std::string(text.defaultValue?text.defaultValue:"");
                const auto display=wide(value);
                if(field.multiline) {
                    field.initial.reserve(display.size());
                    for(wchar_t ch:display) {
                        if(ch==L'\n' && (field.initial.empty() || field.initial.back()!=L'\r'))
                            field.initial.push_back(L'\r');
                        field.initial.push_back(ch);
                    }
                } else field.initial=display;
                const bool fixedPath=!studio_.path().empty() &&
                    spec->environmentRole==tri::EnvironmentRole::ProjectSettings && field.textID=="project.folder";
                addField(wide(text.label?text.label:text.id),std::move(field),text.readOnly || fixedPath);
            }
        }
        layoutInspector();
    }

    bool commitField(HWND control) {
        for(auto& field:fields_) if(field.edit==control) {
            const auto selected=studio_.selected();
            std::string why;
            if(field.choices) {
                const auto index=SendMessageW(control,CB_GETCURSEL,0,0);
                if(index==CB_ERR) return false;
                if(!studio_.setParameter(selected,field.parameter,float(index),why))
                    SendMessageW(control,CB_SETCURSEL,int(tri::graphParamValue(*node(selected),field.parameter)),0);
            } else {
                if(!SendMessageW(control,EM_GETMODIFY,0,0)) return true;
                std::wstring value(GetWindowTextLengthW(control)+1,L'\0');
                value.resize(GetWindowTextW(control,value.data(),int(value.size())));
                if(value==field.initial) return true;
                if(!field.textID.empty()) {
                    auto text=narrow(value);
                    if(text.empty() && !value.empty()) why="文本包含无效字符。";
                    else {
                        if(field.multiline) text.erase(std::remove(text.begin(),text.end(),'\r'),text.end());
                        studio_.setText(selected,field.textID,text,why);
                    }
                } else {
                    wchar_t* end=nullptr;
                    const double number=wcstod(value.c_str(),&end);
                    const bool parsed=end!=value.c_str();
                    while(*end && std::iswspace(*end)) ++end;
                    if(!parsed || *end || !std::isfinite(number) || std::abs(number)>std::numeric_limits<float>::max())
                        why="请输入完整有效的数字。";
                    else studio_.setParameter(selected,field.parameter,float(number),why);
                }
                if(!why.empty()) SetWindowTextW(control,field.initial.c_str());
                else field.initial=std::move(value);
                SendMessageW(control,EM_SETMODIFY,FALSE,0);
            }
            if(!why.empty()) {
                setStatus(why+"  已还原。");
                MessageBeep(MB_ICONWARNING);
                return false;
            }
            setStatus("参数已更新");
            invalidateCanvas();
            return true;
        }
        return true;
    }

    void select(tri::InstanceID id) {
        if(studio_.selected()==id) return;
        studio_.select(id);
        refreshInspector();
        invalidateCanvas();
    }

    void drawCanvas(HDC dc,const RECT& rect) {
        const int state=SaveDC(dc);
        IntersectClipRect(dc,rect.left,rect.top,rect.right,rect.bottom);
        HBRUSH background=CreateSolidBrush(RGB(18,21,23));
        FillRect(dc,&rect,background);
        DeleteObject(background);
        const int step=std::max(px(12),scaled(24));
        const auto origin=worldToScreen(0,0);
        HPEN grid=CreatePen(PS_SOLID,1,RGB(35,42,45));
        HGDIOBJ oldPen=SelectObject(dc,grid);
        for(int x=rect.left+(origin.x-rect.left)%step;x<rect.right;x+=step) {
            MoveToEx(dc,x,rect.top,nullptr);LineTo(dc,x,rect.bottom);
        }
        for(int y=rect.top+(origin.y-rect.top)%step;y<rect.bottom;y+=step) {
            MoveToEx(dc,rect.left,y,nullptr);LineTo(dc,rect.right,y);
        }
        SelectObject(dc,oldPen);
        DeleteObject(grid);
        SetBkMode(dc,TRANSPARENT);

        // Resolve each endpoint without a per-edge scan of all nodes.
        std::map<tri::InstanceID,const tri::GraphNode*> byId;
        for(const auto& item:studio_.graph().nodes) byId.emplace(item.id,&item);
        HPEN edgePen=CreatePen(PS_SOLID,px(2),RGB(121,188,173));
        SelectObject(dc,edgePen);
        for(const auto& edge:studio_.graph().edges) {
            const auto source=byId.find(edge.source),target=byId.find(edge.target);
            if(source==byId.end()||target==byId.end()) continue;
            const POINT a=portPoint(*source->second,false,edge.sourcePort);
            const POINT b=portPoint(*target->second,true,edge.port);
            const LONG offset=std::max<LONG>(scaled(48),std::abs(b.x-a.x)/2);
            const POINT curve[]={a,{a.x+offset,a.y},{b.x-offset,b.y},b};
            PolyBezier(dc,curve,4);
        }
        SelectObject(dc,oldPen);
        DeleteObject(edgePen);
        if(cableStart_) {
            const auto* source=node(cableStart_.node);
            if(source) {
                const POINT a=portPoint(*source,!cableStart_.output,cableStart_.id);
                HPEN cable=CreatePen(PS_DASH,1,RGB(235,205,140));
                SelectObject(dc,cable);
                MoveToEx(dc,a.x,a.y,nullptr);LineTo(dc,mouse_.x,mouse_.y);
                SelectObject(dc,oldPen);
                DeleteObject(cable);
            }
        }

        HFONT cardFont=CreateFontW(-scaled(14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Microsoft YaHei UI");
        SelectObject(dc,cardFont);
        SelectObject(dc,GetStockObject(DC_BRUSH));
        SelectObject(dc,GetStockObject(DC_PEN));
        for(const auto& item:studio_.graph().nodes) {
            const auto* spec=item.unavailable?nullptr:tri::nodeSpec(item.type);
            const RECT box=nodeRect(item);
            RECT clip=box;
            InflateRect(&clip,scaled(6),scaled(6));
            if(!IntersectRect(&clip,&clip,&rect)) continue;
            const bool active=item.id==studio_.selected();
            SetDCBrushColor(dc,active?RGB(55,65,69):RGB(40,48,51));
            SetDCPenColor(dc,active?RGB(242,231,202):RGB(85,100,104));
            RoundRect(dc,box.left,box.top,box.right,box.bottom,scaled(10),scaled(10));
            SetTextColor(dc,spec?RGB(231,234,231):RGB(247,167,137));
            RECT title={box.left+scaled(10),box.top+scaled(6),box.right-scaled(10),box.top+scaled(28)};
            const auto text=spec?wide(spec->title?spec->title:spec->key):L"不可用 · "+wide(item.key);
            const UINT flags=DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX|DT_VCENTER;
            DrawTextW(dc,text.c_str(),-1,&title,flags);
            if(!spec) continue;
            for(bool input:{true,false}) {
                const auto& ports=input?spec->inputs:spec->outputs;
                SetDCBrushColor(dc,input?RGB(231,184,123):RGB(130,196,178));
                SetTextColor(dc,RGB(186,202,202));
                for(size_t i=0;i<ports.size();++i) {
                    const POINT p=portPoint(item,input,int(i));
                    const int radius=scaled(5);
                    Ellipse(dc,p.x-radius,p.y-radius,p.x+radius,p.y+radius);
                    RECT label={box.left+scaled(10),p.y-scaled(10),box.right-scaled(10),p.y+scaled(10)};
                    if(input && i<spec->outputs.size()) label.right=box.left+scaled(86);
                    if(!input && i<spec->inputs.size()) label.left=box.right-scaled(86);
                    const auto description=wide(ports[i].label?ports[i].label:ports[i].id);
                    DrawTextW(dc,description.c_str(),-1,&label,flags|(input?DT_LEFT:DT_RIGHT));
                }
            }
        }
        SelectObject(dc,font_);
        const auto hint=L"双击插入 · 拖空白平移 · 滚轮缩放 · 拖端口连线 · 右键输入端断线 · Delete 删除";
        RECT footer={rect.left+px(12),rect.bottom-px(26),rect.right-px(12),rect.bottom-px(2)};
        SetTextColor(dc,RGB(162,177,179));
        DrawTextW(dc,hint,-1,&footer,DT_SINGLELINE|DT_END_ELLIPSIS);
        RestoreDC(dc,state);
        DeleteObject(cardFont);
    }

    void paint() {
        PAINTSTRUCT paint{};
        HDC dc=BeginPaint(window_,&paint);
        const RECT rect=canvasRect();
        FillRect(dc,&paint.rcPaint,GetSysColorBrush(COLOR_BTNFACE));
        RECT visible{};
        if(IntersectRect(&visible,&rect,&paint.rcPaint)) {
            const int width=rect.right-rect.left,height=rect.bottom-rect.top;
            HDC buffer=CreateCompatibleDC(dc);
            HBITMAP bitmap=CreateCompatibleBitmap(dc,width,height);
            if(buffer && bitmap) {
                auto old=SelectObject(buffer,bitmap);
                SetViewportOrgEx(buffer,-rect.left,-rect.top,nullptr);
                drawCanvas(buffer,rect);
                BitBlt(dc,rect.left,rect.top,width,height,buffer,rect.left,rect.top,SRCCOPY);
                SelectObject(buffer,old);
            } else drawCanvas(dc,rect);
            if(bitmap) DeleteObject(bitmap);
            if(buffer) DeleteDC(buffer);
        }
        EndPaint(window_,&paint);
    }

    void layoutControls() {
        RECT rect{};GetClientRect(window_,&rect);
        MoveWindow(search_,px(8),px(kToolbarHeight+10),px(kLeftWidth-16),px(26),TRUE);
        MoveWindow(palette_,px(8),px(kToolbarHeight+42),px(kLeftWidth-16),
                   std::max<int>(px(50),rect.bottom-px(kToolbarHeight+80)),TRUE);
        MoveWindow(status_,px(8),rect.bottom-px(24),rect.right-px(16),px(24),TRUE);
        int x=8;
        for(HWND button:{newButton_,openButton_,saveButton_,saveAsButton_,undoButton_,redoButton_,
                         playButton_,stopButton_,panicButton_,fitButton_}) {
            if(button==undoButton_ || button==playButton_ || button==fitButton_) x+=12;
            const int width=button==fitButton_?90:button==saveAsButton_?72:56;
            MoveWindow(button,px(x),px(7),px(width),px(28),TRUE);
            x+=width+4;
        }
        layoutInspector();
    }

    bool chooseProject(bool save,std::filesystem::path& result) {
        std::vector<wchar_t> path(32768);
        if(save) {
            const auto initial=studio_.path().empty()?std::wstring(L"Soundnet.json"):studio_.path().wstring();
            if(initial.size()<path.size()) std::copy(initial.begin(),initial.end(),path.begin());
        }
        OPENFILENAMEW dialog{};
        dialog.lStructSize=sizeof(dialog);
        dialog.hwndOwner=window_;
        dialog.lpstrFilter=L"Soundnet 工程 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0";
        dialog.lpstrDefExt=L"json";
        dialog.lpstrFile=path.data();
        dialog.nMaxFile=DWORD(path.size());
        dialog.Flags=OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST);
        std::wstring folder;
        if(save && studio_.path().empty()) {
            for(const auto& item:studio_.graph().nodes) {
                const auto* spec=tri::nodeSpec(item.type);
                if(!spec || spec->environmentRole!=tri::EnvironmentRole::ProjectSettings) continue;
                const auto found=item.texts.find("project.folder");
                if(found!=item.texts.end() && !found->second.empty()) {
                    folder=wide(found->second);
                    dialog.lpstrInitialDir=folder.c_str();
                }
            }
        }
        if(!(save?GetSaveFileNameW(&dialog):GetOpenFileNameW(&dialog))) {
            if(CommDlgExtendedError()) setStatus("Windows 无法打开文件对话框。",true);
            return false;
        }
        result=path.data();
        return true;
    }

    bool saveProject(bool saveAs=false) {
        if(!commitField(GetFocus())) return false;
        auto path=studio_.path();
        if((saveAs||path.empty()) && !chooseProject(true,path)) return false;
        std::string why;
        if(!studio_.saveProject(path,why)) {setStatus(why,true);return false;}
        refreshInspector();
        setStatus("工程已保存");
        return true;
    }

    bool confirmChanges() {
        if(!commitField(GetFocus())) return false;
        if(!studio_.dirty()) return true;
        const int choice=MessageBoxW(window_,L"工程有未保存的更改。是否保存？",L"Soundnet Studio",
                                     MB_YESNOCANCEL|MB_ICONWARNING);
        return choice==IDNO || (choice==IDYES && saveProject());
    }

    bool changeProject(bool open,std::filesystem::path path={}) {
        if(open && !localProject(path)) {
            setStatus("请选择单个本地 .json 工程文件。",true);
            return false;
        }
        if(!confirmChanges()) return false;
        std::string why;
        if(!(open?studio_.openProject(path,why):studio_.newProject(why))) {setStatus(why,true);return false;}
        if(open) fitCanvas();
        else {zoom_=1.;panX_=panY_=0;}
        refreshInspector();
        setStatus(open?"工程已打开":"已新建工程");
        invalidateCanvas();
        return true;
    }

    void addSelectedPalette() {
        const auto selection=SendMessageW(palette_,LB_GETCURSEL,0,0);
        if(selection==LB_ERR) return;
        const auto* spec=tri::nodeSpec(int(SendMessageW(palette_,LB_GETITEMDATA,selection,0)));
        if(!spec) return;
        const auto rect=canvasRect();
        float x=float((rect.right-rect.left-2*px(18))/(2*scale())-panX_-kCardWidth/2);
        float y=float((rect.bottom-rect.top-2*px(18))/(2*scale())-panY_-30);
        for(int offset=0;offset<8;++offset) {
            bool occupied=false;
            for(const auto& item:studio_.graph().nodes)
                if(std::abs(item.x-x)<16 && std::abs(item.y-y)<16) {occupied=true;break;}
            if(!occupied) break;
            x+=22;y+=22;
        }
        std::string why;
        tri::InstanceID added=0;
        if(!studio_.addNode(spec->key,added,x,y,why)) {setStatus(why,true);return;}
        SetFocus(window_);
        refreshInspector();
        setStatus("节点已添加");
        invalidateCanvas();
    }

    void cancelDrag() {
        cableStart_={};movingNode_=0;panning_=false;
        if(GetCapture()==window_) ReleaseCapture();
        invalidateCanvas();
    }

    void finishDrag(POINT point) {
        if(GetCapture()!=window_) return;
        mouse_=point;
        const auto start=cableStart_;
        const auto moving=movingNode_;
        cancelDrag();
        std::string why;
        if(start) {
            const auto canvas=canvasRect();
            if(!PtInRect(&canvas,point)) return;
            const auto end=portAt(point);
            if(!end || start.output==end.output) return;
            const auto& source=start.output?start:end;
            const auto& target=start.output?end:start;
            if(!studio_.connect(source.node,source.id,target.node,target.id,why)) setStatus(why,true);
            else setStatus("连接已更新");
        } else if(const auto* item=node(moving)) {
            const double x=item->x+(mouse_.x-anchor_.x)/scale();
            const double y=item->y+(mouse_.y-anchor_.y)/scale();
            if(!studio_.moveNode(moving,float(x),float(y),why)) setStatus(why,true);
            else refreshTitle();
        }
    }

    void handleWheel(WPARAM wParam,LPARAM lParam) {
        if(GetCapture()==window_) return;
        POINT point{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
        ScreenToClient(window_,&point);
        const auto rect=canvasRect();
        const auto delta=GET_WHEEL_DELTA_WPARAM(wParam);
        if(point.x>=rect.right && IsWindowVisible(scroll_)) {
            firstField_+=delta>0?-3:3;
            layoutInspector();
        }
        if(!PtInRect(&rect,point)) return;
        const double oldScale=scale();
        zoom_=std::clamp(zoom_*std::pow(1.1,double(delta)/WHEEL_DELTA),kMinZoom,2.5);
        const double factor=1/scale()-1/oldScale;
        panX_+=(point.x-rect.left-px(18))*factor;
        panY_+=(point.y-rect.top-px(18))*factor;
        invalidateCanvas();
    }

    void command(int id) {
        std::string why;
        switch(id) {
            case kNew: changeProject(false);break;
            case kOpen: {
                std::filesystem::path path;
                if(chooseProject(false,path)) changeProject(true,path);
                break;
            }
            case kFit: fitCanvas();break;
            case kSave: case kSaveAs: saveProject(id==kSaveAs);break;
            case kPlay:
                if(!studio_.start(why)) setStatus(why,true);
                else setStatus("播放中 · WASAPI "+std::to_string(int(studio_.sampleRate()))+" Hz");
                break;
            case kStop: studio_.stop();setStatus("已停止");break;
            case kPanic: studio_.panic();setStatus("已急停");break;
            case kUndo: case kRedo:
                if(!commitField(GetFocus())) break;
                if(!(id==kUndo?studio_.undo(why):studio_.redo(why))) setStatus(why);
                else {
                    refreshInspector();
                    setStatus(id==kUndo?"已撤销":"已重做");
                    invalidateCanvas();
                }
                break;
        }
    }

    HWND button(const wchar_t* title,int id) {
        return CreateWindowW(L"BUTTON",title,WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,
                             0,0,0,0,window_,HMENU(INT_PTR(id)),instance_,nullptr);
    }

    LRESULT handle(UINT message,WPARAM wParam,LPARAM lParam) {
        switch(message) {
            case WM_CREATE: {
                INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};
                InitCommonControlsEx(&controls);
                newButton_=button(L"新建",kNew);openButton_=button(L"打开",kOpen);
                saveButton_=button(L"保存",kSave);saveAsButton_=button(L"另存为",kSaveAs);
                undoButton_=button(L"撤销",kUndo);redoButton_=button(L"重做",kRedo);
                fitButton_=button(L"适配画布",kFit);
                playButton_=button(L"播放",kPlay);stopButton_=button(L"停止",kStop);panicButton_=button(L"急停",kPanic);
                search_=CreateWindowExW(WS_EX_CLIENTEDGE,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,
                                         0,0,0,0,window_,HMENU(INT_PTR(kSearch)),instance_,nullptr);
                SendMessageW(search_,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"搜索节点"));
                palette_=CreateWindowExW(WS_EX_CLIENTEDGE,L"LISTBOX",L"",
                    WS_CHILD|WS_VISIBLE|LBS_NOTIFY|WS_VSCROLL|LBS_NOINTEGRALHEIGHT,
                    0,0,0,0,window_,HMENU(INT_PTR(kPalette)),instance_,nullptr);
                status_=CreateWindowW(L"STATIC",L"就绪",WS_CHILD|WS_VISIBLE|SS_LEFT|SS_NOPREFIX|SS_ENDELLIPSIS,
                    0,0,0,0,window_,HMENU(INT_PTR(kStatus)),instance_,nullptr);
                inspectorTitle_=CreateWindowW(L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_LEFT|SS_NOPREFIX|SS_ENDELLIPSIS,
                    0,0,0,0,window_,nullptr,instance_,nullptr);
                scroll_=CreateWindowW(L"SCROLLBAR",L"",WS_CHILD|SBS_VERT,
                    0,0,0,0,window_,HMENU(INT_PTR(kScroll)),instance_,nullptr);
                if(!search_ || !palette_ || !status_ || !inspectorTitle_ || !scroll_) return -1;
                updateFont();
                refreshPalette();
                refreshInspector();
                layoutControls();
                setStatus(studio_.diagnostic());
                SetTimer(window_,kTimer,250,nullptr);
                return 0;
            }
            case WM_GETMINMAXINFO: {
                auto* limits=reinterpret_cast<MINMAXINFO*>(lParam);
                limits->ptMinTrackSize={px(810),px(430)};
                return 0;
            }
            case WM_DPICHANGED: {
                const auto* rect=reinterpret_cast<RECT*>(lParam);
                updateFont();
                SetWindowPos(window_,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,
                             SWP_NOACTIVATE|SWP_NOZORDER);
                layoutControls();
                return 0;
            }
            case WM_SIZE:
                if(wParam!=SIZE_MINIMIZED && search_) {layoutControls();InvalidateRect(window_,nullptr,FALSE);}
                return 0;
            case WM_TIMER:
                if(wParam==kTimer && studio_.playing()) {
                    std::string why;
                    if(!studio_.pollPlayback(why)) setStatus(why,true);
                }
                return 0;
            case WM_PAINT: paint();return 0;
            case WM_ERASEBKGND: return 1;
            case WM_LBUTTONDOWN: {
                mouse_=anchor_={GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
                const auto rect=canvasRect();
                if(!PtInRect(&rect,mouse_)) break;
                SetFocus(window_);
                cableStart_=portAt(mouse_);
                if(!cableStart_) {
                    movingNode_=nodeAt(mouse_);
                    select(movingNode_);
                    panning_=movingNode_==0;
                }
                SetCapture(window_);
                return 0;
            }
            case WM_MOUSEMOVE:
                if(GetCapture()==window_) {
                    const POINT point{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
                    if(panning_) {panX_+=(point.x-mouse_.x)/scale();panY_+=(point.y-mouse_.y)/scale();}
                    mouse_=point;
                    invalidateCanvas();
                }
                return 0;
            case WM_LBUTTONUP: finishDrag({GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)});return 0;
            case WM_CAPTURECHANGED: case WM_CANCELMODE: cancelDrag();return 0;
            case WM_RBUTTONUP: {
                const POINT point{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
                const auto rect=canvasRect();
                if(!PtInRect(&rect,point)) break;
                const auto port=portAt(point);
                if(port&&!port.output) {
                    std::string why;
                    if(!studio_.disconnect(port.node,port.id,why)) setStatus(why);
                    else {setStatus("已断开该输入端的连线");invalidateCanvas();}
                }
                return 0;
            }
            case WM_MOUSEWHEEL: handleWheel(wParam,lParam);return 0;
            case WM_DROPFILES:
                cancelDrag();
                changeProject(true,droppedProject(reinterpret_cast<HDROP>(wParam)));
                return 0;
            case WM_VSCROLL:
                if(reinterpret_cast<HWND>(lParam)==scroll_) {
                    switch(LOWORD(wParam)) {
                        case SB_LINEUP: --firstField_;break;
                        case SB_LINEDOWN: ++firstField_;break;
                        case SB_PAGEUP: firstField_-=5;break;
                        case SB_PAGEDOWN: firstField_+=5;break;
                        case SB_THUMBPOSITION: case SB_THUMBTRACK: firstField_=HIWORD(wParam);break;
                    }
                    layoutInspector();
                }
                return 0;
            case WM_KEYDOWN:
                if(wParam==VK_ESCAPE) {cancelDrag();return 0;}
                if(wParam==VK_HOME) {cancelDrag();fitCanvas();return 0;}
                if(wParam==VK_DELETE && studio_.selected()) {
                    cancelDrag();
                    std::string why;
                    if(!studio_.removeNode(studio_.selected(),why)) setStatus(why,true);
                    else {refreshInspector();setStatus("节点已删除");invalidateCanvas();}
                    return 0;
                }
                if(wParam==VK_SPACE) {command(studio_.playing()?kStop:kPlay);return 0;}
                break;
            case WM_COMMAND: {
                const int id=LOWORD(wParam),code=HIWORD(wParam);
                if(id==kSearch && code==EN_CHANGE) {refreshPalette();return 0;}
                if(id==kPalette && code==LBN_DBLCLK) {addSelectedPalette();return 0;}
                if(id>=kFieldStart && (code==EN_KILLFOCUS || code==CBN_SELCHANGE)) {
                    commitField(reinterpret_cast<HWND>(lParam));
                    return 0;
                }
                if(((id>=kNew && id<=kRedo)||id==kFit) && code==BN_CLICKED) {command(id);return 0;}
                break;
            }
            case WM_CLOSE:
                cancelDrag();
                if(confirmChanges()) DestroyWindow(window_);
                return 0;
            case WM_DESTROY:
                KillTimer(window_,kTimer);
                studio_.stop();
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(window_,message,wParam,lParam);
    }

public:
    explicit StudioWindow(HINSTANCE instance):instance_(instance) {}
    ~StudioWindow() {if(font_) DeleteObject(font_);}

    bool shortcut(const MSG& message) {
        if(message.message!=WM_KEYDOWN) return false;
        const auto key=message.wParam;
        if(GetKeyState(VK_CONTROL)&0x8000) {
            const bool shift=(GetKeyState(VK_SHIFT)&0x8000)!=0;
            int id=0;
            if(key=='N') id=kNew;
            if(key=='O') id=kOpen;
            if(key=='S') id=shift?kSaveAs:kSave;
            if(key=='Z'||key=='Y') {
                // Leave native text editing shortcuts to the focused edit control.
                if(message.hwnd==search_ || GetDlgCtrlID(message.hwnd)>=kFieldStart) return false;
                id=key=='Y'||shift?kRedo:kUndo;
            }
            if(id) {cancelDrag();command(id);return true;}
        }
        if(key==VK_RETURN && message.hwnd==palette_) {addSelectedPalette();return true;}
        for(const auto& field:fields_) if(field.edit==message.hwnd && !field.choices) {
            if(key==VK_ESCAPE) {
                SetWindowTextW(field.edit,field.initial.c_str());
                SetFocus(window_);
                return true;
            }
            if(key==VK_RETURN&&!field.multiline) {SetFocus(window_);return true;}
        }
        return false;
    }

    bool create(bool visible) {
        WNDCLASSEXW klass{};
        klass.cbSize=sizeof(klass);klass.hInstance=instance_;klass.lpfnWndProc=windowProc;
        klass.lpszClassName=kWindowClass;klass.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        klass.hbrBackground=GetSysColorBrush(COLOR_BTNFACE);klass.style=CS_HREDRAW|CS_VREDRAW;
        if(!RegisterClassExW(&klass) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
        dpi_=GetDpiForSystem();
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
        window_=CreateWindowExW(WS_EX_ACCEPTFILES,kWindowClass,L"Soundnet Studio",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
            CW_USEDEFAULT,CW_USEDEFAULT,std::min<LONG>(px(1440),work.right-work.left),
            std::min<LONG>(px(860),work.bottom-work.top),nullptr,nullptr,instance_,this);
        if(!window_) return false;
        if(visible) {ShowWindow(window_,SW_SHOW);UpdateWindow(window_);}
        return true;
    }

    bool openFile(const std::filesystem::path& path) {
        return changeProject(true,path);
    }

    bool testProjectDrop(const std::filesystem::path& path) {
        if(!openFile(path)) return false;
        const auto expected=studio_.path();
        if(!changeProject(false)) return false;
        // Exercise the same Unicode DROPFILES payload the shell sends. The
        // message handler takes ownership and calls DragFinish.
        const auto& name=expected.native();
        auto block=GlobalAlloc(GHND,sizeof(DROPFILES)+(name.size()+2)*sizeof(wchar_t));
        if(!block) return false;
        auto* drop=static_cast<DROPFILES*>(GlobalLock(block));
        if(!drop) {GlobalFree(block);return false;}
        drop->pFiles=sizeof(DROPFILES);
        drop->fWide=TRUE;
        std::copy(name.begin(),name.end(),reinterpret_cast<wchar_t*>(drop+1));
        GlobalUnlock(block);
        SendMessageW(window_,WM_DROPFILES,reinterpret_cast<WPARAM>(block),0);
        if(studio_.path()!=expected || studio_.dirty()) return false;
        if(zoom_>kMinZoom) {
            const auto rect=canvasRect();
            for(const auto& item:studio_.graph().nodes) {
                const auto card=nodeRect(item);
                if(card.left<rect.left || card.top<rect.top ||
                   card.right>rect.right || card.bottom>rect.bottom) return false;
            }
        }
        return true;
    }

    bool selfTest(const std::filesystem::path& path) {
        // Exercise the real native controls and graph without opening a device.
        if(!create(false)) return false;
        if(!path.empty() && !testProjectDrop(path)) {
            DestroyWindow(window_);
            return false;
        }
        const auto count=studio_.graph().nodes.size();
        SetWindowTextW(search_,L"soundnet.noise");
        SendMessageW(palette_,LB_SETCURSEL,0,0);
        addSelectedPalette();
        bool ok=(!path.empty() || count>=2) && studio_.graph().nodes.size()==count+1 && fields_.size()>=2;
        if(ok) {
            const auto* item=node(studio_.selected());
            const auto point=portPoint(*item,false,0);
            ok=portAt(point).node==item->id && studio_.selfTest();
            const auto field=fields_.front();
            SetWindowTextW(field.edit,L"0.125");
            SendMessageW(field.edit,EM_SETMODIFY,TRUE,0);
            ok=ok && commitField(field.edit) &&
                tri::graphParamValue(*node(studio_.selected()),field.parameter)==.125f;
            command(kUndo);
            command(kUndo);
            ok=ok && !studio_.dirty() && studio_.graph().nodes.size()==count;
        }
        DestroyWindow(window_);
        return ok;
    }
};

} // namespace

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int argc=0;
    auto** argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv) return 1;
    const bool check=argc>1 && !wcscmp(argv[1],L"--self-test");
    const bool version=argc==2 && !wcscmp(argv[1],L"--version");
    const int fileIndex=check?2:1;
    const std::filesystem::path path=argc>fileIndex?argv[fileIndex]:L"";
    LocalFree(argv);
    if(version) return 0;
    if(argc>fileIndex+1 || (argc>fileIndex && path.empty())) return 2;
    auto window=std::make_unique<StudioWindow>(instance);
    if(check) return window->selfTest(path)?0:1;
    if(!window->create(true)) return 1;
    if(!path.empty()) window->openFile(path);
    MSG message{};
    while(GetMessageW(&message,nullptr,0,0)>0) {
        if(window->shortcut(message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return int(message.wParam);
}
#else
int main() { return 0; }
#endif
