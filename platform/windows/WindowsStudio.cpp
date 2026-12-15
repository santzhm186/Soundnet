#include "WindowsStudio.hpp"
#include "ProjectStore.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <limits>
#include <utility>

namespace tri::win32 {
namespace {

const GraphNode* findNode(const GraphSpec& graph,InstanceID id) {
    for(const auto& node:graph.nodes) if(node.id==id) return &node;
    return nullptr;
}
GraphNode* findNode(GraphSpec& graph,InstanceID id) {
    for(auto& node:graph.nodes) if(node.id==id) return &node;
    return nullptr;
}
std::string exceptionMessage(const char* action,const std::exception& error) {
    return std::string(action)+": "+error.what();
}
std::string exceptionMessage(const char* action) {
    return std::string(action)+"。";
}

// Bound history by both edit count and approximate document storage. Audio
// samples are immutable shared handles. Text and MIDI data are copied.
size_t graphBytes(const GraphSpec& graph) noexcept {
    size_t size=graph.nodes.size()*sizeof(GraphNode)+graph.edges.size()*sizeof(GraphEdge)
               +graph.documentExtras.size()+graph.projectId.size();
    for(const auto& node:graph.nodes) {
        size+=node.key.size()+node.documentExtras.size()+node.unavailableReason.size()
             +node.clip.events.size()*sizeof(ClipEvent)+node.parameters.size()*64;
        for(const auto& text:node.texts) size+=96+text.first.size()+text.second.size();
    }
    for(const auto& edge:graph.edges)
        size+=edge.documentExtras.size()+edge.sourcePortId.size()+edge.portId.size();
    return size;
}
constexpr size_t historyLimit=32;
constexpr size_t noSavedEdit=std::numeric_limits<size_t>::max();

} // namespace

WindowsStudio::WindowsStudio() {
    // Do not allocate while recording an edit after publication to the engine.
    edits_.reserve(historyLimit+1);
    std::string why;
    if(!newProject(why)) setDiagnostic(why);
}

WindowsStudio::~WindowsStudio() noexcept {
    stop();
}

void WindowsStudio::setDiagnostic(std::string why) {
    if(why.empty()) why="Windows studio operation failed.";
    diagnostic_=std::move(why);
}

bool WindowsStudio::containsNode(InstanceID id) const noexcept {
    return id!=0 && findNode(document_,id)!=nullptr;
}

void WindowsStudio::updateNextInstanceID() noexcept {
    nextInstanceID_=1;
    for(const auto& node:document_.nodes) {
        if(node.id==std::numeric_limits<InstanceID>::max()) {
            nextInstanceID_=0;
            return;
        }
        if(node.id>=nextInstanceID_) nextInstanceID_=node.id+1;
    }
    if(nextInstanceID_==0) nextInstanceID_=1;
}

void WindowsStudio::commitEdit(GraphSpec candidate,bool positionOnly) {
    if(savedCursor_>cursor_) savedCursor_=noSavedEdit;
    edits_.resize(cursor_);
    const auto previousBytes=graphBytes(document_);
    edits_.push_back({std::move(document_),selected_,positionOnly,previousBytes});
    document_=std::move(candidate);
    ++cursor_;
    size_t bytes=0;
    for(const auto& edit:edits_) bytes+=edit.bytes;
    while(cursor_>historyLimit || (cursor_>1 && bytes>performance::maxProjectManifestBytes)) {
        bytes-=edits_.front().bytes;
        edits_.erase(edits_.begin());
        --cursor_;
        if(savedCursor_==0) savedCursor_=noSavedEdit;
        else if(savedCursor_!=noSavedEdit) --savedCursor_;
    }
}

bool WindowsStudio::restoreEdit(bool forward,std::string& why) {
    if(forward ? !canRedo() : !canUndo()) {
        setDiagnostic(forward?"没有可重做的操作。":"没有可撤销的操作。");
        why=diagnostic_;
        return false;
    }
    try {
        auto& edit=edits_[forward?cursor_:cursor_-1];
        // Save As changes the project root independently of the edit history.
        if(!path_.empty()) for(auto& node:edit.graph.nodes) {
            const auto* spec=nodeSpec(node.type);
            if(!spec || spec->environmentRole!=EnvironmentRole::ProjectSettings) continue;
            const auto* current=findNode(document_,node.id);
            if(current && current->texts.count("project.folder"))
                node.texts["project.folder"]=current->texts.at("project.folder");
        }
        if(!edit.positionOnly && !engine_->publish(edit.graph,true)) {
            setDiagnostic("无法恢复执行图。");
            why=diagnostic_;
            return false;
        }
        edit.bytes=graphBytes(document_);
        std::swap(document_,edit.graph);
        std::swap(selected_,edit.selected);
        if(forward) ++cursor_; else --cursor_;
        updateNextInstanceID();
        diagnostic_.clear();
        why.clear();
        return true;
    } catch(const std::exception& error) {
        setDiagnostic(exceptionMessage("无法恢复编辑",error));
        why=diagnostic_;
        return false;
    }
}

bool WindowsStudio::installGraph(GraphSpec candidate,bool markDirty,std::string& why) {
    try {
        std::string validation;
        if(!normalizeGraph(candidate,&validation)) {
            setDiagnostic(validation);
            why=diagnostic_;
            return false;
        }
        CompiledGraph plan;
        if(!compileGraph(candidate,plan,&validation,true) || plan.fatal()) {
            if(validation.empty()) validation=plan.reason();
            setDiagnostic(validation);
            why=diagnostic_;
            return false;
        }
        // InstanceGraph::publish prepares and publishes a complete runtime plan.  It
        // retains its previous plan when it rejects the candidate, so the
        // document and engine remain a matched pair on every failure path.
        if(!engine_->publish(candidate,true)) {
            setDiagnostic("无法发布新的执行图。");
            why=diagnostic_;
            return false;
        }
        if(markDirty) commitEdit(std::move(candidate),false);
        else {
            document_=std::move(candidate);
            edits_.clear();
            cursor_=savedCursor_=0;
        }
        updateNextInstanceID();
        if(!containsNode(selected_)) selected_=0;
        diagnostic_.clear();
        why.clear();
        return true;
    } catch(const std::exception& error) {
        setDiagnostic(exceptionMessage("图校验或发布失败",error));
        why=diagnostic_;
        return false;
    } catch(...) {
        setDiagnostic(exceptionMessage("图校验或发布失败"));
        why=diagnostic_;
        return false;
    }
}

bool WindowsStudio::newProject(std::string& why) {
    try {
        GraphSpec candidate=ProjectStore::newGraph();
        if(!installGraph(std::move(candidate),false,why)) return false;
        if(playing_) stop();
        path_.clear();
        selected_=0;
        diagnostic_.clear();
        why.clear();
        return true;
    } catch(const std::exception& error) {
        setDiagnostic(exceptionMessage("无法建立新工程",error));
        why=diagnostic_;
        return false;
    } catch(...) {
        setDiagnostic(exceptionMessage("无法建立新工程"));
        why=diagnostic_;
        return false;
    }
}

bool WindowsStudio::newProject() {
    std::string why;
    return newProject(why);
}

bool WindowsStudio::openProject(const std::filesystem::path& file,std::string& why) {
    if(file.empty()) {
        setDiagnostic("工程路径为空。");
        why=diagnostic_;
        return false;
    }
    try {
        GraphSpec candidate;
        std::string loadWhy;
        if(!ProjectStore::load(file,candidate,loadWhy)) {
            setDiagnostic(loadWhy.empty()?"无法读取工程文件。":loadWhy);
            why=diagnostic_;
            return false;
        }
        if(!installGraph(std::move(candidate),false,why)) return false;
        if(playing_) stop();
        path_=file;
        selected_=0;
        diagnostic_.clear();
        why.clear();
        return true;
    } catch(const std::exception& error) {
        setDiagnostic(exceptionMessage("无法打开工程",error));
        why=diagnostic_;
        return false;
    } catch(...) {
        setDiagnostic(exceptionMessage("无法打开工程"));
        why=diagnostic_;
        return false;
    }
}

bool WindowsStudio::openProject(const std::filesystem::path& file) {
    std::string why;
    return openProject(file,why);
}

bool WindowsStudio::saveProject(std::string& why) {
    if(path_.empty()) {
        setDiagnostic("工程尚未保存，请先指定工程路径。");
        why=diagnostic_;
        return false;
    }
    return saveProject(path_,why);
}

bool WindowsStudio::saveProject() {
    std::string why;
    return saveProject(why);
}

bool WindowsStudio::saveProject(const std::filesystem::path& file,std::string& why) {
    if(file.empty()) {
        setDiagnostic("工程路径为空。");
        why=diagnostic_;
        return false;
    }
    try {
        std::string saveWhy;
        if(!ProjectStore::save(file,document_,saveWhy)) {
            setDiagnostic(saveWhy.empty()?"无法保存工程文件。":saveWhy);
            why=diagnostic_;
            return false;
        }
        path_=file;
        savedCursor_=cursor_;
        diagnostic_.clear();
        why.clear();
        return true;
    } catch(const std::exception& error) {
        setDiagnostic(exceptionMessage("无法保存工程",error));
        why=diagnostic_;
        return false;
    } catch(...) {
        setDiagnostic(exceptionMessage("无法保存工程"));
        why=diagnostic_;
        return false;
    }
}

bool WindowsStudio::saveProject(const std::filesystem::path& file) {
    std::string why;
    return saveProject(file,why);
}

bool WindowsStudio::applyGraph(const GraphSpec& candidate,std::string& why) {
    return installGraph(candidate,true,why);
}

bool WindowsStudio::applyGraph(const GraphSpec& candidate) {
    std::string why;
    return applyGraph(candidate,why);
}

bool WindowsStudio::addNodeWithPosition(const std::string& key,float x,float y,
                                        InstanceID& id,std::string& why) {
    id=0;
    if(key.empty()) {
        setDiagnostic("节点 key 不能为空。");
        why=diagnostic_;
        return false;
    }
    const NodeSpec* descriptor=nodeSpecForKey(key.c_str());
    if(!descriptor || !descriptor->instantiable) {
        setDiagnostic("节点类型不存在或不可实例化："+key);
        why=diagnostic_;
        return false;
    }
    try {
        InstanceID candidateID=nextInstanceID_?nextInstanceID_:1;
        for(;;) {
            if(!containsNode(candidateID)) break;
            if(candidateID==std::numeric_limits<InstanceID>::max()) {
                setDiagnostic("节点 ID 已耗尽。");
                why=diagnostic_;
                return false;
            }
            ++candidateID;
        }
        GraphSpec candidate=document_;
        GraphNode node;
        node.id=candidateID;
        node.type=descriptor->type;
        node.key=descriptor->key;
        node.nodeVersion=descriptor->nodeVersion;
        node.stateVersion=descriptor->stateVersion;
        node.x=x;
        node.y=y;
        candidate.nodes.push_back(std::move(node));
        if(!installGraph(std::move(candidate),true,why)) return false;
        id=candidateID;
        selected_=id;
        return true;
    } catch(const std::exception& error) {
        setDiagnostic(exceptionMessage("无法添加节点",error));
        why=diagnostic_;
        return false;
    } catch(...) {
        setDiagnostic(exceptionMessage("无法添加节点"));
        why=diagnostic_;
        return false;
    }
}

bool WindowsStudio::addNode(const std::string& key,InstanceID& id,float x,float y,
                            std::string& why) {
    return addNodeWithPosition(key,x,y,id,why);
}

bool WindowsStudio::addNode(const std::string& key,float x,float y,InstanceID& id,
                            std::string& why) {
    return addNodeWithPosition(key,x,y,id,why);
}

bool WindowsStudio::addNode(const std::string& key,InstanceID& id,std::string& why) {
    return addNodeWithPosition(key,0.0f,0.0f,id,why);
}

bool WindowsStudio::addNode(const std::string& key,InstanceID& id) {
    std::string why;
    return addNode(key,id,why);
}

InstanceID WindowsStudio::addNode(const std::string& key,float x,float y) {
    InstanceID id=0;
    std::string why;
    if(!addNodeWithPosition(key,x,y,id,why)) return 0;
    return id;
}

bool WindowsStudio::removeNode(InstanceID id,std::string& why) {
    const auto* current=findNode(document_,id);
    if(!current) {
        setDiagnostic("节点不存在。");
        why=diagnostic_;
        return false;
    }
    const auto* spec=nodeSpec(current->type);
    if(spec && spec->environmentRole!=EnvironmentRole::None) {
        setDiagnostic("不能删除工程环境节点。");
        why=diagnostic_;
        return false;
    }
    try {
        GraphSpec candidate=document_;
        candidate.nodes.erase(std::remove_if(candidate.nodes.begin(),candidate.nodes.end(),
                                             [id](const GraphNode& node){return node.id==id;}),
                              candidate.nodes.end());
        candidate.edges.erase(std::remove_if(candidate.edges.begin(),candidate.edges.end(),
                                             [id](const GraphEdge& edge){
                                                 return edge.source==id||edge.target==id;
                                             }),
                              candidate.edges.end());
        if(!installGraph(std::move(candidate),true,why)) return false;
        if(selected_==id) selected_=0;
        return true;
    } catch(const std::exception& error) {
        setDiagnostic(exceptionMessage("无法删除节点",error));
        why=diagnostic_;
        return false;
    } catch(...) {
        setDiagnostic(exceptionMessage("无法删除节点"));
        why=diagnostic_;
        return false;
    }
}

bool WindowsStudio::removeNode(InstanceID id) {
    std::string why;
    return removeNode(id,why);
}

bool WindowsStudio::moveNode(InstanceID id,float x,float y,std::string& why) {
    const auto* current=findNode(document_,id);
    if(!current) {
        setDiagnostic("节点不存在。");
        why=diagnostic_;
        return false;
    }
    if(current->x==x && current->y==y) {
        diagnostic_.clear();
        why.clear();
        return true;
    }
    if(!std::isfinite(x)||!std::isfinite(y)||
       std::abs(x)>projectstore::detail::maxCanvasCoordinate ||
       std::abs(y)>projectstore::detail::maxCanvasCoordinate) {
        setDiagnostic("节点位置超出画布范围。");
        why=diagnostic_;
        return false;
    }
    try {
        GraphSpec candidate=document_;
        GraphNode* node=findNode(candidate,id);
        node->x=x;
        node->y=y;
        // Canvas coordinates have no effect on processing. Rebuilding
        // the engine here would reset playback on every drag.
        commitEdit(std::move(candidate),true);
        diagnostic_.clear();
        why.clear();
        return true;
    } catch(const std::exception& error) {
        setDiagnostic(exceptionMessage("无法移动节点",error));
        why=diagnostic_;
        return false;
    } catch(...) {
        setDiagnostic(exceptionMessage("无法移动节点"));
        why=diagnostic_;
        return false;
    }
}

bool WindowsStudio::moveNode(InstanceID id,float x,float y) {
    std::string why;
    return moveNode(id,x,y,why);
}

bool WindowsStudio::connectByIDs(InstanceID source,const std::string& sourcePort,
                                 InstanceID target,const std::string& targetPort,
                                 std::string& why) {
    const GraphNode* sourceNode=findNode(document_,source);
    const GraphNode* targetNode=findNode(document_,target);
    if(!sourceNode||!targetNode) {
        setDiagnostic("连接引用了不存在的节点。");
        why=diagnostic_;
        return false;
    }
    if(sourcePort.empty()||targetPort.empty()) {
        setDiagnostic("连接端口 key 不能为空。");
        why=diagnostic_;
        return false;
    }
    const int sourceType=sourceNode->type?sourceNode->type:nodeTypeForKey(sourceNode->key.c_str());
    const int targetType=targetNode->type?targetNode->type:nodeTypeForKey(targetNode->key.c_str());
    const int sourceIndex=nodePortIndex(sourceType,false,sourcePort.c_str());
    const int targetIndex=nodePortIndex(targetType,true,targetPort.c_str());
    if(sourceIndex<0||targetIndex<0) {
        setDiagnostic("连接引用了不存在的描述端口。");
        why=diagnostic_;
        return false;
    }
    try {
        GraphSpec candidate=document_;
        GraphEdge edge;
        edge.source=source;
        edge.target=target;
        edge.sourcePort=sourceIndex;
        edge.port=targetIndex;
        edge.sourcePortId=nodePortId(sourceType,false,size_t(sourceIndex));
        edge.portId=nodePortId(targetType,true,size_t(targetIndex));
        candidate.edges.push_back(std::move(edge));
        return installGraph(std::move(candidate),true,why);
    } catch(const std::exception& error) {
        setDiagnostic(exceptionMessage("无法建立连接",error));
        why=diagnostic_;
        return false;
    } catch(...) {
        setDiagnostic(exceptionMessage("无法建立连接"));
        why=diagnostic_;
        return false;
    }
}

bool WindowsStudio::connect(InstanceID source,const std::string& sourcePort,
                            InstanceID target,const std::string& targetPort,
                            std::string& why) {
    return connectByIDs(source,sourcePort,target,targetPort,why);
}

bool WindowsStudio::connect(InstanceID source,const std::string& sourcePort,
                            InstanceID target,const std::string& targetPort) {
    std::string why;
    return connectByIDs(source,sourcePort,target,targetPort,why);
}

bool WindowsStudio::connect(InstanceID source,InstanceID target,
                            const std::string& sourcePort,const std::string& targetPort,
                            std::string& why) {
    return connectByIDs(source,sourcePort,target,targetPort,why);
}

bool WindowsStudio::connect(InstanceID source,InstanceID target,
                            const std::string& sourcePort,const std::string& targetPort) {
    std::string why;
    return connectByIDs(source,sourcePort,target,targetPort,why);
}

bool WindowsStudio::disconnectByIDs(InstanceID source,const std::string& sourcePort,
                                    InstanceID target,const std::string& targetPort,
                                    std::string& why) {
    if(!containsNode(source)||!containsNode(target)) {
        setDiagnostic("连接引用了不存在的节点。");
        why=diagnostic_;
        return false;
    }
    try {
        GraphSpec candidate=document_;
        size_t before=candidate.edges.size();
        candidate.edges.erase(std::remove_if(candidate.edges.begin(),candidate.edges.end(),
                                             [&](const GraphEdge& edge) {
                                                 if(edge.source!=source||edge.target!=target)return false;
                                                 const GraphNode* sourceNode=findNode(candidate,source);
                                                 const GraphNode* targetNode=findNode(candidate,target);
                                                 const int sourceType=sourceNode?sourceNode->type:0;
                                                 const int targetType=targetNode?targetNode->type:0;
                                                 const std::string actualSource=!edge.sourcePortId.empty()
                                                     ?edge.sourcePortId
                                                     :std::string(nodePortId(sourceType,false,size_t(edge.sourcePort)));
                                                 const std::string actualTarget=!edge.portId.empty()
                                                     ?edge.portId
                                                     :std::string(nodePortId(targetType,true,size_t(edge.port)));
                                                 return actualSource==sourcePort&&actualTarget==targetPort;
                                             }),
                              candidate.edges.end());
        if(candidate.edges.size()==before) {
            setDiagnostic("指定的连接不存在。");
            why=diagnostic_;
            return false;
        }
        return installGraph(std::move(candidate),true,why);
    } catch(const std::exception& error) {
        setDiagnostic(exceptionMessage("无法断开连接",error));
        why=diagnostic_;
        return false;
    } catch(...) {
        setDiagnostic(exceptionMessage("无法断开连接"));
        why=diagnostic_;
        return false;
    }
}

bool WindowsStudio::disconnect(InstanceID source,const std::string& sourcePort,
                               InstanceID target,const std::string& targetPort,
                               std::string& why) {
    return disconnectByIDs(source,sourcePort,target,targetPort,why);
}

bool WindowsStudio::disconnect(InstanceID source,const std::string& sourcePort,
                               InstanceID target,const std::string& targetPort) {
    std::string why;
    return disconnectByIDs(source,sourcePort,target,targetPort,why);
}

bool WindowsStudio::disconnect(InstanceID source,InstanceID target,
                               const std::string& sourcePort,const std::string& targetPort,
                               std::string& why) {
    return disconnectByIDs(source,sourcePort,target,targetPort,why);
}

bool WindowsStudio::disconnect(InstanceID source,InstanceID target,
                               const std::string& sourcePort,const std::string& targetPort) {
    std::string why;
    return disconnectByIDs(source,sourcePort,target,targetPort,why);
}

bool WindowsStudio::disconnect(InstanceID target,const std::string& inputPort,
                               std::string& why) {
    if(!containsNode(target)) {
        setDiagnostic("节点不存在。");
        why=diagnostic_;
        return false;
    }
    if(inputPort.empty()) {
        setDiagnostic("输入端口 key 不能为空。");
        why=diagnostic_;
        return false;
    }
    try {
        GraphSpec candidate=document_;
        const GraphNode* targetNode=findNode(candidate,target);
        const int targetType=targetNode?targetNode->type:0;
        const int targetIndex=nodePortIndex(targetType,true,inputPort.c_str());
        if(targetIndex<0) {
            setDiagnostic("输入端口不存在。");
            why=diagnostic_;
            return false;
        }
        const size_t before=candidate.edges.size();
        candidate.edges.erase(std::remove_if(candidate.edges.begin(),candidate.edges.end(),
                                             [&](const GraphEdge& edge) {
                                                 if(edge.target!=target)return false;
                                                 if(!edge.portId.empty())return edge.portId==inputPort;
                                                 return edge.port==targetIndex;
                                             }),
                              candidate.edges.end());
        if(candidate.edges.size()==before) {
            setDiagnostic("指定的输入连接不存在。");
            why=diagnostic_;
            return false;
        }
        return installGraph(std::move(candidate),true,why);
    } catch(const std::exception& error) {
        setDiagnostic(exceptionMessage("无法断开连接",error));
        why=diagnostic_;
        return false;
    } catch(...) {
        setDiagnostic(exceptionMessage("无法断开连接"));
        why=diagnostic_;
        return false;
    }
}

bool WindowsStudio::disconnect(InstanceID target,const std::string& inputPort) {
    std::string why;
    return disconnect(target,inputPort,why);
}

bool WindowsStudio::setParameterByID(InstanceID node,int parameter,float value,
                                     std::string& why) {
    const GraphNode* current=findNode(document_,node);
    if(!current) {
        setDiagnostic("节点不存在。");
        why=diagnostic_;
        return false;
    }
    const int type=current->type?current->type:nodeTypeForKey(current->key.c_str());
    if(parameter<0||!nodeAcceptsParam(type,parameter)) {
        setDiagnostic("参数不属于该节点。");
        why=diagnostic_;
        return false;
    }
    if(graphParamValue(*current,parameter)==value) {
        why.clear();
        diagnostic_.clear();
        return true;
    }
    try {
        GraphSpec candidate=document_;
        GraphNode* edited=findNode(candidate,node);
        edited->parameters[parameter]=value;
        return installGraph(std::move(candidate),true,why);
    } catch(const std::exception& error) {
        setDiagnostic(exceptionMessage("无法设置参数",error));
        why=diagnostic_;
        return false;
    } catch(...) {
        setDiagnostic(exceptionMessage("无法设置参数"));
        why=diagnostic_;
        return false;
    }
}

bool WindowsStudio::setParameter(InstanceID node,int parameter,float value,std::string& why) {
    return setParameterByID(node,parameter,value,why);
}

bool WindowsStudio::setParameter(InstanceID node,int parameter,float value) {
    std::string why;
    return setParameterByID(node,parameter,value,why);
}

bool WindowsStudio::setParameter(InstanceID node,const std::string& parameter,float value,
                                 std::string& why) {
    const GraphNode* current=findNode(document_,node);
    if(!current) {
        setDiagnostic("节点不存在。");
        why=diagnostic_;
        return false;
    }
    const int type=current->type?current->type:nodeTypeForKey(current->key.c_str());
    const int id=nodeParamIdForKey(type,parameter.c_str());
    if(id<0) {
        setDiagnostic("参数 key 不属于该节点："+parameter);
        why=diagnostic_;
        return false;
    }
    return setParameterByID(node,id,value,why);
}

bool WindowsStudio::setParameter(InstanceID node,const std::string& parameter,float value) {
    std::string why;
    return setParameter(node,parameter,value,why);
}

bool WindowsStudio::setText(InstanceID node,const std::string& textID,
                            const std::string& value,std::string& why) {
    const GraphNode* current=findNode(document_,node);
    if(!current) {
        setDiagnostic("节点不存在。");
        why=diagnostic_;
        return false;
    }
    const int type=current->type?current->type:nodeTypeForKey(current->key.c_str());
    const auto* declared=nodeTextSpec(type,textID.c_str());
    if(!declared) {
        setDiagnostic("文本 key 不属于该节点："+textID);
        why=diagnostic_;
        return false;
    }
    if(declared->readOnly || (!path_.empty() && textID=="project.folder" &&
                             nodeSpec(type)->environmentRole==EnvironmentRole::ProjectSettings)) {
        setDiagnostic("文本参数为只读。");
        why=diagnostic_;
        return false;
    }
    if(!utf8::isValidUtf8(value) || value.find('\0')!=std::string::npos) {
        setDiagnostic("文本参数必须为有效 UTF-8 字符串。");
        why=diagnostic_;
        return false;
    }
    if(auto it=current->texts.find(textID);it!=current->texts.end() && it->second==value) {
        why.clear();
        diagnostic_.clear();
        return true;
    }
    try {
        GraphSpec candidate=document_;
        GraphNode* edited=findNode(candidate,node);
        edited->texts[textID]=value;
        return installGraph(std::move(candidate),true,why);
    } catch(const std::exception& error) {
        setDiagnostic(exceptionMessage("无法设置文本",error));
        why=diagnostic_;
        return false;
    } catch(...) {
        setDiagnostic(exceptionMessage("无法设置文本"));
        why=diagnostic_;
        return false;
    }
}

bool WindowsStudio::setText(InstanceID node,const std::string& textID,
                            const std::string& value) {
    std::string why;
    return setText(node,textID,value,why);
}

bool WindowsStudio::select(InstanceID id,std::string& why) {
    if(id==0) {
        selected_=0;
        why.clear();
        diagnostic_.clear();
        return true;
    }
    if(!containsNode(id)) {
        setDiagnostic("节点不存在。");
        why=diagnostic_;
        return false;
    }
    selected_=id;
    diagnostic_.clear();
    why.clear();
    return true;
}

bool WindowsStudio::select(InstanceID id) {
    std::string why;
    return select(id,why);
}

bool WindowsStudio::start(std::string& why) {
    if(playing_) {
        why.clear();
        diagnostic_.clear();
        return true;
    }
#if defined(_WIN32) && defined(SOUNDNET_HAS_WASAPI)
    try {
        CompiledGraph plan;
        if(!compileGraph(document_,plan,&why,false)) {
            setDiagnostic(why);
            return false;
        }
        double deviceRate=sampleRate_;
        int maxFrames=0;
        std::string outputWhy;
        if(!output_.open(deviceRate,maxFrames,outputWhy)) {
            setDiagnostic(outputWhy.empty()?"无法打开 Windows 音频设备。":outputWhy);
            why=diagnostic_;
            return false;
        }
        if(!(deviceRate>0.0)||maxFrames<=0) {
            output_.close();
            setDiagnostic("Windows 音频设备返回了无效的采样率或缓冲区。");
            why=diagnostic_;
            return false;
        }
        sampleRate_=deviceRate;
        engine_->prepare(sampleRate_);
        engine_->setProcessingEnabled(true);
        engine_->setHostTransport(true,0.0);
        if(!output_.start(this,&WindowsStudio::renderCallback,outputWhy)) {
            engine_->clearHostTransport();
            engine_->setProcessingEnabled(false);
            engine_->panic();
            output_.close();
            setDiagnostic(outputWhy.empty()?"无法启动 Windows 音频设备。":outputWhy);
            why=diagnostic_;
            return false;
        }
        playing_=true;
        diagnostic_.clear();
        why.clear();
        return true;
    } catch(const std::exception& error) {
        output_.close();
        engine_->clearHostTransport();
        engine_->setProcessingEnabled(false);
        engine_->panic();
        setDiagnostic(exceptionMessage("无法开始播放",error));
        why=diagnostic_;
        return false;
    } catch(...) {
        output_.close();
        engine_->clearHostTransport();
        engine_->setProcessingEnabled(false);
        engine_->panic();
        setDiagnostic(exceptionMessage("无法开始播放"));
        why=diagnostic_;
        return false;
    }
#else
    setDiagnostic("当前构建未启用 WASAPI 播放，可继续离线编辑工程。");
    why=diagnostic_;
    return false;
#endif
}

bool WindowsStudio::start() {
    std::string why;
    return start(why);
}

bool WindowsStudio::pollPlayback(std::string& why) {
    why.clear();
#if defined(_WIN32) && defined(SOUNDNET_HAS_WASAPI)
    if(playing_ && !output_.playbackStatus(why)) {
        stop();
        setDiagnostic(why);
        return false;
    }
#endif
    return true;
}

void WindowsStudio::stop() noexcept {
#if defined(_WIN32) && defined(SOUNDNET_HAS_WASAPI)
    output_.stop();
    output_.close();
#endif
    if(playing_) {
        playing_=false;
        engine_->clearHostTransport();
        engine_->setProcessingEnabled(false);
        engine_->panic();
    }
}

void WindowsStudio::panic() noexcept {
    engine_->panic();
}

void WindowsStudio::renderCallback(void* context,float* left,float* right,int frames) noexcept {
    if(!context) return;
    static_cast<WindowsStudio*>(context)->engine_->render(nullptr,nullptr,left,right,frames);
}

void WindowsStudio::render(float* left,float* right,int frames) noexcept {
    engine_->render(nullptr,nullptr,left,right,frames);
}

bool WindowsStudio::selfTest(std::string& why) const {
    try {
        CompiledGraph plan;
        if(!compileGraph(document_,plan,&why,false) || plan.fatal()) {
            if(why.empty()) why=plan.reason();
            return false;
        }
        auto test=std::make_unique<InstanceGraph>();
        if(!test->publish(document_,false)) {
            why="无法为自检发布执行图。";
            return false;
        }
        test->prepare(sampleRate_>0.0?sampleRate_:48000.0);
        std::array<float,32> left{},right{};
        test->render(nullptr,nullptr,left.data(),right.data(),int(left.size()));
        test->render(nullptr,nullptr,nullptr,nullptr,int(left.size()));
        for(size_t i=0;i<left.size();++i) {
            if(!std::isfinite(left[i])||!std::isfinite(right[i])) {
                why="自检渲染返回了非有限音频。";
                return false;
            }
        }
        why.clear();
        return true;
    } catch(const std::exception& error) {
        why=exceptionMessage("Windows studio 自检失败",error);
        return false;
    } catch(...) {
        why=exceptionMessage("Windows studio 自检失败");
        return false;
    }
}

bool WindowsStudio::selfTest() const {
    std::string why;
    return selfTest(why);
}

} // namespace tri::win32
