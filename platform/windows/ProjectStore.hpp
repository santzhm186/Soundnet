#pragma once
// Foundation-free Windows graph persistence for the canonical v4 memory graph
// and the v6 disk manifest. Resource tables are deliberately left to the
// Windows resource adapter; graph-only projects remain fully round-trippable.
#include "../GraphSpec.hpp"
#include "../PerformanceBudget.hpp"
#include "../ProjectPath.hpp"
#include "Json.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <string>
#include <string_view>

namespace tri::projectstore {

namespace detail {
inline constexpr uint64_t maxJsonInteger=9007199254740991ull;
inline constexpr float maxCanvasCoordinate=10000000.f;
inline constexpr size_t maxTextBytes=256ull*1024;
inline constexpr size_t maxNodeTextBytes=1024ull*1024;
inline constexpr int diskVersion=6;

inline bool fail(std::string& why,std::string message) { why=std::move(message);return false; }
inline bool finite(double value) { return std::isfinite(value); }
inline bool validKey(std::string_view value,std::string& why,const char* label,bool namespaced=false) {
    if(value.empty()||value.size()>256||!json::isValidUtf8(value))return fail(why,std::string(label)+" is invalid");
    bool dot=false;
    for(size_t i=0;i<value.size();++i) {
        const unsigned char c=static_cast<unsigned char>(value[i]);
        if(c=='.')dot=true;
        const bool alnum=(c>='0'&&c<='9')||(c>='A'&&c<='Z')||(c>='a'&&c<='z');
        if(!(alnum||c=='_'||c=='-'||c=='.')||
           ((c=='_'||c=='-'||c=='.')&&(i==0||i+1==value.size())))
            return fail(why,std::string(label)+" is not a stable key");
    }
    if(namespaced&&!dot)return fail(why,std::string(label)+" must be namespaced");
    return true;
}
inline const json::Value* member(const json::Value& value,const char* key) { return value.find(key); }
inline bool stringValue(const json::Value* value,std::string& result,std::string& why,
                        const char* label,bool required=true) {
    if(!value) { if(required)return fail(why,std::string(label)+" is required");result.clear();return true; }
    if(!value->isString())return fail(why,std::string(label)+" must be a string");
    result=value->stringValue;return true;
}
inline bool boolValue(const json::Value* value,bool& result,std::string& why,
                      const char* label,bool defaultValue=false) {
    if(!value){result=defaultValue;return true;}
    if(!value->isBoolean())return fail(why,std::string(label)+" must be a boolean");
    result=value->booleanValue;return true;
}
inline bool numberValue(const json::Value* value,double& result,std::string& why,
                        const char* label,bool required=true) {
    if(!value){if(required)return fail(why,std::string(label)+" is required");result=0;return true;}
    if(!value->isNumber()||!finite(value->numberValue))return fail(why,std::string(label)+" must be finite");
    result=value->numberValue;return true;
}
inline bool integerValue(const json::Value* value,uint64_t& result,std::string& why,const char* label,
                         uint64_t minimum=1,uint64_t maximum=maxJsonInteger,bool required=true) {
    double number=0;
    if(!numberValue(value,number,why,label,required))return false;
    if(number<static_cast<double>(minimum)||number>static_cast<double>(maximum)||std::trunc(number)!=number)
        return fail(why,std::string(label)+" is outside integer bounds");
    result=static_cast<uint64_t>(number);return true;
}
inline bool coordinate(const json::Value* value,float& result,std::string& why,const char* label) {
    double number=0;
    if(!numberValue(value,number,why,label))return false;
    if(std::fabs(number)>maxCanvasCoordinate)return fail(why,std::string(label)+" is outside canvas bounds");
    result=static_cast<float>(number);return std::isfinite(result)||fail(why,std::string(label)+" is not finite");
}
inline bool readVersion(const json::Value* value,uint64_t& result,std::string& why,const char* label,uint64_t maximum) {
    return integerValue(value,result,why,label,1,maximum);
}
inline bool textValue(const std::string& value,std::string& why,const char* label) {
    if(value.size()>maxTextBytes||value.find('\0')!=std::string::npos||!json::isValidUtf8(value))return fail(why,std::string(label)+" is invalid or too large");
    return true;
}
inline bool readParameters(const json::Value* raw,GraphNode& node,const NodeSpec* spec,
                           bool strict,std::string& why) {
    if(!raw)return true;
    if(!raw->isObject())return fail(why,"node parameters must be an object");
    for(const auto& entry:raw->objectValue) {
        if(!validKey(entry.first,why,"parameter key"))return false;
        if(!entry.second.isNumber()||!finite(entry.second.numberValue))return fail(why,"parameter value must be finite");
        if(!spec)continue;
        const int id=nodeParamIdForKey(spec->type,entry.first.c_str());
        if(id<0){if(strict)return fail(why,"parameter is not declared: "+entry.first);continue;}
        const ParamSpec* parameter=nodeParamSpec(spec->type,id);
        const float value=static_cast<float>(entry.second.numberValue);
        if(!parameter||!parameter->info||!std::isfinite(value)||value<parameter->info->min||value>parameter->info->max)
            return fail(why,"parameter is outside its declared range: "+entry.first);
        if(parameter->discrete&&std::trunc(entry.second.numberValue)!=entry.second.numberValue)
            return fail(why,"discrete parameter is not an integer: "+entry.first);
        node.parameters[id]=value;
    }
    return true;
}
inline bool readTexts(const json::Value* raw,GraphNode& node,const NodeSpec* spec,
                      bool strict,std::string& why) {
    if(!raw)return true;
    if(!raw->isObject())return fail(why,"node texts must be an object");
    size_t total=0;
    for(const auto& entry:raw->objectValue) {
        if(!validKey(entry.first,why,"text key"))return false;
        if(!entry.second.isString())return fail(why,"text value must be a string");
        if(!textValue(entry.second.stringValue,why,"text value"))return false;
        total+=entry.second.stringValue.size();
        if(total>maxNodeTextBytes)return fail(why,"node text parameters exceed budget");
        if(spec) {
            const TextSpec* declared=nodeTextSpec(spec->type,entry.first.c_str());
            if(!declared){if(strict)return fail(why,"text parameter is not declared: "+entry.first);continue;}
            if(entry.second.stringValue.size()>declared->maxBytes)return fail(why,"text parameter exceeds capacity");
        }
        node.texts[entry.first]=entry.second.stringValue;
    }
    return true;
}
// A graph-only adapter must never accept a resource-bearing document then
// save a graph with its clips, takes, or text references silently removed.
inline bool graphOnly(const json::Value& row,std::string& why) {
    for(const auto* key:{"asset","assetRef","textRefs","resources","resourceRefs",
                         "resourceCollections","textResourceTypes"})
        if(row.find(key))
            return fail(why,std::string("Windows Studio 暂不支持带素材的工程，无法处理字段 ")+key+"。");
    return true;
}

inline bool validateGraph(GraphSpec& graph,std::string& why) {
    if(graph.nodes.size()>maxGraphNodes||graph.edges.size()>maxGraphEdges)
        return fail(why,"graph exceeds node or edge budget");
    if(graph.projectId.empty())graph.projectId="local";
    if(graph.projectId.size()>4096||graph.projectId.find('\0')!=std::string::npos||!json::isValidUtf8(graph.projectId))
        return fail(why,"projectId is invalid");
    if(!normalizeGraph(graph,&why))return false;
    std::map<InstanceID,const GraphNode*> index;
    for(const auto& node:graph.nodes) {
        if(node.id==0||node.id>maxJsonInteger||!index.emplace(node.id,&node).second)
            return fail(why,"node ID is invalid or duplicated");
        if(!validKey(node.key,why,"nodeKey",true))return false;
        if(!node.nodeVersion||!node.stateVersion)return fail(why,"invalid node version");
        if(!std::isfinite(node.x)||!std::isfinite(node.y)||std::fabs(node.x)>maxCanvasCoordinate||std::fabs(node.y)>maxCanvasCoordinate)
            return fail(why,"node coordinate is outside bounds");
        if(node.sample||!node.clip.events.empty()||node.clip.lengthBeats!=0||node.model.pitches!=NoteModel{}.pitches)
            return fail(why,"Windows Studio 暂不支持保存工程素材："+node.key);
        size_t total=0;
        for(const auto& text:node.texts) {
            if(!validKey(text.first,why,"text key")||!textValue(text.second,why,"text value"))return false;
            total+=text.second.size();
            if(total>maxNodeTextBytes)return fail(why,"node text parameters exceed budget");
            const auto* declared=node.unavailable?nullptr:nodeTextSpec(node.type,text.first.c_str());
            if(!text.second.empty()&&(text.first=="gen.takes"||(declared&&declared->assetExtension)))
                return fail(why,"Windows Studio 暂不支持工程文本素材："+text.first);
        }
        if(node.unavailable) {
            if(!node.parameters.empty())return fail(why,"missing node has unresolved numeric parameter IDs");
            continue;
        }
        const NodeSpec* spec=nodeSpecForKey(node.key.c_str());
        if(!spec||node.type!=spec->type)return fail(why,"node type and key do not match");
        if(node.nodeVersion!=spec->nodeVersion||node.stateVersion!=spec->stateVersion)
            return fail(why,"node version is unsupported");
        if(node.bypass&&!nodeHas(spec->capabilities,CapBypassable))return fail(why,"node does not support bypass");
    }
    for(auto& edge:graph.edges) {
        auto source=index.find(edge.source),target=index.find(edge.target);
        if(source==index.end()||target==index.end())return fail(why,"edge references a missing node");
        if(!validKey(edge.sourcePortId,why,"sourcePort")||!validKey(edge.portId,why,"port"))return false;
        // normalizeGraph intentionally leaves both ports alone when an endpoint
        // is unavailable. Resolve the known end so a later edit uses its true port.
        if(!source->second->unavailable) {
            edge.sourcePort=nodePortIndex(source->second->type,false,edge.sourcePortId.c_str());
            if(edge.sourcePort<0)return fail(why,"edge source port is invalid");
        }
        if(!target->second->unavailable) {
            edge.port=nodePortIndex(target->second->type,true,edge.portId.c_str());
            if(edge.port<0)return fail(why,"edge target port is invalid");
        }
    }
    CompiledGraph plan;
    return compileGraph(graph,plan,&why,true);
}

inline std::string projectID() {
    static std::atomic<uint64_t> serial{0};
    const auto now=std::chrono::system_clock::now().time_since_epoch().count();
    return "windows-"+std::to_string(now)+"-"+std::to_string(++serial);
}

inline bool validPath(const std::filesystem::path& path,std::string& why) {
    if(path.empty()||path.filename().empty()||path.filename()==".")return fail(why,"project path must name a file");
    for(const auto& part:path.relative_path())
        if(part!="." && !projectpath::safeComponent(part.u8string()))
            return fail(why,"project path contains an unsafe component");
    return true;
}

inline bool setFolder(const std::filesystem::path& path,GraphSpec& graph,std::string& why) {
    std::error_code error;
    const auto absolute=std::filesystem::absolute(path,error);
    if(error)return fail(why,"cannot locate the project folder: "+error.message());
    const auto folder=absolute.lexically_normal().parent_path().u8string();
    for(auto& node:graph.nodes) {
        const auto* spec=node.unavailable?nullptr:nodeSpecForKey(node.key.c_str());
        if(!spec||spec->environmentRole!=EnvironmentRole::ProjectSettings)continue;
        const auto* field=nodeTextSpec(spec->type,"project.folder");
        if(!field||folder.size()>field->maxBytes||!json::isValidUtf8(folder))
            return fail(why,"invalid project folder");
        node.texts["project.folder"]=folder;
    }
    return true;
}
inline bool readFile(const std::filesystem::path& path,std::string& text,std::string& why) {
    std::error_code error;const auto size=std::filesystem::file_size(path,error);
    if(error)return fail(why,"cannot stat project file: "+error.message());
    if(size>performance::maxProjectManifestBytes)return fail(why,"project file exceeds 64 MiB budget");
    std::ifstream input(path,std::ios::binary);if(!input)return fail(why,"cannot open project file");
    text.resize(static_cast<size_t>(size));
    if(size&&!input.read(text.data(),static_cast<std::streamsize>(size)))return fail(why,"cannot read project file");
    return true;
}
inline json::Value num(uint64_t value){return json::Value::number(static_cast<double>(value));}

// Move only fields the graph model does not interpret into its opaque
// metadata. This keeps extensions attached to their owner across edits.
inline bool storeExtras(json::Value& raw,std::initializer_list<const char*> known,
                        std::string& extras,std::string& why) {
    for(const auto* key:known)raw.objectValue.erase(key);
    if(raw.objectValue.empty())return true;
    return json::write(raw,extras,why);
}
inline bool restoreExtras(const std::string& extras,json::Value& raw,std::string& why) {
    if(extras.empty()) {raw=json::Value::object();return true;}
    if(!json::parse(extras,raw,why))return false;
    return raw.isObject()||fail(why,"document metadata must be an object");
}

inline bool decodeText(std::string_view text,GraphSpec& result,std::string& why) {
    json::Value root;
    json::Limits limits;
    limits.maxBytes=performance::maxProjectManifestBytes;
    if(!json::parse(text,root,why,limits))return false;
    if(!root.isObject())return fail(why,"project JSON root must be an object");
    uint64_t version=0;
    if(!readVersion(member(root,"version"),version,why,"version",diskVersion))return false;
    if(version!=4&&version!=diskVersion)return fail(why,"only v4 and v6 projects are supported");
    if(!graphOnly(root,why))return false;

    GraphSpec graph;
    if(!stringValue(member(root,"projectId"),graph.projectId,why,"projectId",false))return false;
    if(auto* settings=root.find("settings")) {
        if(!settings->isObject())return fail(why,"settings must be an object");
        if(!boolValue(settings->find("environmentRequired"),graph.environmentRequired,why,"environmentRequired"))return false;
        settings->objectValue.erase("environmentRequired");
        if(settings->objectValue.empty())root.objectValue.erase("settings");
    }
    auto* nodes=root.find("nodes");
    auto* edges=root.find("edges");
    if(!nodes||!edges||!nodes->isArray()||!edges->isArray())return fail(why,"nodes and edges must be arrays");
    if(nodes->arrayValue.size()>maxGraphNodes||edges->arrayValue.size()>maxGraphEdges)return fail(why,"graph exceeds budget");
    graph.nodes.reserve(nodes->arrayValue.size());
    graph.edges.reserve(edges->arrayValue.size());
    for(auto& raw:nodes->arrayValue) {
        if(!raw.isObject())return fail(why,"node must be an object");
        if(!graphOnly(raw,why))return false;
        GraphNode node;
        if(!integerValue(raw.find("id"),node.id,why,"node.id"))return false;
        if(!coordinate(raw.find("x"),node.x,why,"node.x")||!coordinate(raw.find("y"),node.y,why,"node.y"))return false;
        if(!stringValue(raw.find("nodeKey"),node.key,why,"nodeKey")||!validKey(node.key,why,"nodeKey",true))return false;
        uint64_t nodeVersion=1,stateVersion=1;
        if(raw.find("nodeVersion")&&!readVersion(raw.find("nodeVersion"),nodeVersion,why,"nodeVersion",UINT16_MAX))return false;
        if(raw.find("stateVersion")&&!readVersion(raw.find("stateVersion"),stateVersion,why,"stateVersion",UINT8_MAX))return false;
        node.nodeVersion=static_cast<uint16_t>(nodeVersion);
        node.stateVersion=static_cast<uint8_t>(stateVersion);
        if(!boolValue(raw.find("bypass"),node.bypass,why,"bypass"))return false;
        bool unavailable=false;
        if(!boolValue(raw.find("unavailable"),unavailable,why,"unavailable"))return false;
        const NodeSpec* spec=nodeSpecForKey(node.key.c_str());
        if(spec&&!unavailable&&nodeVersion==spec->nodeVersion&&stateVersion==spec->stateVersion) {
            node.type=spec->type;
        } else {
            node.unavailable=true;
            node.unavailableReason=spec?"unsupported node version: "+node.key:"missing node package: "+node.key;
            spec=nullptr;
        }
        if(!readParameters(raw.find("parameters"),node,spec,true,why)||
           !readTexts(raw.find("texts"),node,spec,true,why))return false;
        // A missing package has no local key -> numeric parameter table.
        if(!node.unavailable)raw.objectValue.erase("parameters");
        if(!storeExtras(raw,{"id","x","y","nodeKey","nodeVersion","stateVersion","bypass","texts"},
                        node.documentExtras,why))return false;
        graph.nodes.push_back(std::move(node));
    }
    for(auto& raw:edges->arrayValue) {
        if(!raw.isObject())return fail(why,"edge must be an object");
        GraphEdge edge;
        if(!integerValue(raw.find("source"),edge.source,why,"edge.source")||
           !integerValue(raw.find("target"),edge.target,why,"edge.target"))return false;
        if(!stringValue(raw.find("sourcePort"),edge.sourcePortId,why,"sourcePort")||
           !stringValue(raw.find("port"),edge.portId,why,"port")||
           !validKey(edge.sourcePortId,why,"sourcePort")||!validKey(edge.portId,why,"port"))return false;
        if(!storeExtras(raw,{"source","target","sourcePort","port"},edge.documentExtras,why))return false;
        graph.edges.push_back(std::move(edge));
    }
    if(!storeExtras(root,{"version","projectId","nodes","edges"},graph.documentExtras,why))return false;
    if(!validateGraph(graph,why))return false;
    result=std::move(graph);
    return true;
}

inline bool encodeText(GraphSpec& graph,std::string& output,std::string& why) {
    if(!validateGraph(graph,why))return false;
    json::Value root;
    if(!restoreExtras(graph.documentExtras,root,why)||!graphOnly(root,why))return false;
    root.objectValue["version"]=num(diskVersion);
    root.objectValue["projectId"]=json::Value::string(graph.projectId);
    auto& settings=root.objectValue["settings"];
    if(settings.isNull())settings=json::Value::object();
    if(!settings.isObject())return fail(why,"settings must be an object");
    settings.objectValue["environmentRequired"]=json::Value::boolean(graph.environmentRequired);
    json::Value nodes=json::Value::array();
    nodes.arrayValue.reserve(graph.nodes.size());
    for(const auto& node:graph.nodes) {
        json::Value raw;
        if(!restoreExtras(node.documentExtras,raw,why)||!graphOnly(raw,why))return false;
        raw.objectValue["id"]=num(node.id);
        raw.objectValue["x"]=json::Value::number(node.x);
        raw.objectValue["y"]=json::Value::number(node.y);
        raw.objectValue["nodeKey"]=json::Value::string(node.key);
        raw.objectValue["nodeVersion"]=num(node.nodeVersion);
        raw.objectValue["stateVersion"]=num(node.stateVersion);
        if(!node.unavailable) {
            json::Value parameters=json::Value::object();
            for(const auto& parameter:node.parameters) {
                const ParamSpec* spec=nodeParamSpec(node.type,parameter.first);
                if(!spec||!spec->key)return fail(why,"parameter has no stable key");
                parameters.objectValue[spec->key]=json::Value::number(parameter.second);
            }
            raw.objectValue["parameters"]=std::move(parameters);
        }
        const auto* spec=node.unavailable?nullptr:nodeSpec(node.type);
        json::Value texts=json::Value::object();
        for(const auto& text:node.texts) {
            // File locations belong to the local session. Both hosts resolve
            // the project folder when opening a file, including after a move.
            if(spec&&spec->environmentRole==EnvironmentRole::ProjectSettings&&text.first=="project.folder")continue;
            texts.objectValue[text.first]=json::Value::string(text.second);
        }
        if(!texts.objectValue.empty())raw.objectValue["texts"]=std::move(texts);
        if(node.bypass)raw.objectValue["bypass"]=json::Value::boolean(true);
        nodes.arrayValue.push_back(std::move(raw));
    }
    root.objectValue["nodes"]=std::move(nodes);
    json::Value edges=json::Value::array();
    edges.arrayValue.reserve(graph.edges.size());
    for(const auto& edge:graph.edges) {
        json::Value raw;
        if(!restoreExtras(edge.documentExtras,raw,why))return false;
        raw.objectValue["source"]=num(edge.source);
        raw.objectValue["target"]=num(edge.target);
        raw.objectValue["sourcePort"]=json::Value::string(edge.sourcePortId);
        raw.objectValue["port"]=json::Value::string(edge.portId);
        edges.arrayValue.push_back(std::move(raw));
    }
    root.objectValue["edges"]=std::move(edges);
    json::Limits limits;
    limits.maxBytes=performance::maxProjectManifestBytes-1; // reserve final newline
    if(!json::write(root,output,why,limits))return false;
    output.push_back('\n');
    return true;
}

inline bool saveSnapshot(const std::filesystem::path& path,GraphSpec graph,GraphSpec* live,std::string& why) {
    if(!validPath(path,why)||!setFolder(path,graph,why))return false;
    std::string text;
    if(!encodeText(graph,text,why)||!projectpath::atomicWriteText(path,text,why))return false;
    if(live)*live=std::move(graph);
    return true;
}
} // namespace detail

class ProjectStore {
public:
    static GraphSpec newGraph() {
        GraphSpec graph;
        graph.projectId=detail::projectID();
        graph.environmentRequired=true;
        InstanceID id=1;
        for(const auto& spec:nodeSpecs())if(spec.environmentRole!=EnvironmentRole::None) {
            GraphNode node;
            node.id=id++;
            node.type=spec.type;
            node.key=spec.key?spec.key:"";
            node.nodeVersion=spec.nodeVersion;
            node.stateVersion=spec.stateVersion;
            node.x=40;
            node.y=40+float((node.id-1)*140);
            for(int parameter:spec.params) {
                const auto* p=nodeParamSpec(spec.type,parameter);
                if(p&&p->info)node.parameters[parameter]=p->info->def;
            }
            for(const auto& text:spec.texts)
                if(text.defaultValue&&*text.defaultValue)node.texts[text.id]=text.defaultValue;
            graph.nodes.push_back(std::move(node));
        }
        return graph;
    }
    static bool decode(std::string_view text,GraphSpec& graph,std::string& why) {
        return detail::decodeText(text,graph,why);
    }
    static bool encode(const GraphSpec& graph,std::string& text,std::string& why) {
        GraphSpec snapshot=graph;
        return detail::encodeText(snapshot,text,why);
    }
    static std::string encode(const GraphSpec& graph,std::string* why=nullptr) {
        std::string text,local;
        if(!encode(graph,text,why?*why:local))return {};
        return text;
    }
    static bool load(const std::filesystem::path& path,GraphSpec& graph,std::string& why) {
        std::string text;
        GraphSpec candidate;
        if(!detail::validPath(path,why)||!detail::readFile(path,text,why)||
           !decode(text,candidate,why)||!detail::setFolder(path,candidate,why))return false;
        graph=std::move(candidate);
        return true;
    }
    static bool save(const std::filesystem::path& path,const GraphSpec& graph,std::string& why) {
        return detail::saveSnapshot(path,graph,nullptr,why);
    }
    static bool save(const std::filesystem::path& path,GraphSpec& graph,std::string& why) {
        return detail::saveSnapshot(path,graph,&graph,why);
    }
};

inline GraphSpec newGraph(){return ProjectStore::newGraph();}
inline bool decode(std::string_view text,GraphSpec& graph,std::string& why){return ProjectStore::decode(text,graph,why);}
inline bool encode(const GraphSpec& graph,std::string& text,std::string& why){return ProjectStore::encode(graph,text,why);}
inline bool load(const std::filesystem::path& path,GraphSpec& graph,std::string& why){return ProjectStore::load(path,graph,why);}
inline bool save(const std::filesystem::path& path,const GraphSpec& graph,std::string& why){return ProjectStore::save(path,graph,why);}
inline bool save(const std::filesystem::path& path,GraphSpec& graph,std::string& why){return ProjectStore::save(path,graph,why);}

} // namespace tri::projectstore

namespace tri::win32 {
using ProjectStore=projectstore::ProjectStore;
using projectstore::decode;using projectstore::encode;using projectstore::load;using projectstore::newGraph;using projectstore::save;
}
