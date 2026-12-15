#pragma once
// Headless controller/model for the native Windows studio host.
//
// This class is deliberately independent of the GUI.  Document edits are
// copied, normalized, compiled, and only then published to InstanceGraph; the audio
// callback receives the InstanceGraph directly and never touches this model.
#include "../GraphSpec.hpp"
#include "../runtime/InstanceGraph.hpp"
#if defined(_WIN32) && defined(SOUNDNET_HAS_WASAPI)
#include "../audio/WasapiOutput.hpp"
#endif
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace tri::win32 {

class WindowsStudio final {
    GraphSpec document_;
    std::unique_ptr<InstanceGraph> engine_=std::make_unique<InstanceGraph>();
#if defined(_WIN32) && defined(SOUNDNET_HAS_WASAPI)
    WasapiOutput output_;
#endif
    std::filesystem::path path_;
    std::string diagnostic_;
    InstanceID selected_=0;
    uint64_t nextInstanceID_=1;
    double sampleRate_=48000.0;
    bool playing_=false;

    // The active state stays in document_. Undo/redo swaps it with one slot.
    struct Edit {
        GraphSpec graph;
        InstanceID selected;
        bool positionOnly;
        size_t bytes;
    };
    std::vector<Edit> edits_;
    size_t cursor_=0,savedCursor_=0;
    void commitEdit(GraphSpec candidate,bool positionOnly);
    bool restoreEdit(bool forward,std::string& why);
    bool installGraph(GraphSpec candidate,bool markDirty,std::string& why);
    bool addNodeWithPosition(const std::string& key,float x,float y,InstanceID& id,
                             std::string& why);
    bool connectByIDs(InstanceID source,const std::string& sourcePort,
                      InstanceID target,const std::string& targetPort,
                      std::string& why);
    bool disconnectByIDs(InstanceID source,const std::string& sourcePort,
                         InstanceID target,const std::string& targetPort,
                         std::string& why);
    bool setParameterByID(InstanceID node,int parameter,float value,std::string& why);
    void updateNextInstanceID() noexcept;
    bool containsNode(InstanceID id) const noexcept;
    void setDiagnostic(std::string why);

public:
    WindowsStudio();
    ~WindowsStudio() noexcept;
    WindowsStudio(const WindowsStudio&)=delete;
    WindowsStudio& operator=(const WindowsStudio&)=delete;

    // ProjectStore owns the on-disk format.  A new document always comes from
    // ProjectStore::newGraph(), including the two required environment nodes.
    bool newProject(std::string& why);
    bool newProject();
    bool openProject(const std::filesystem::path& file,std::string& why);
    bool openProject(const std::filesystem::path& file);
    bool saveProject(std::string& why);
    bool saveProject();
    bool saveProject(const std::filesystem::path& file,std::string& why);
    bool saveProject(const std::filesystem::path& file);

    const GraphSpec& graph() const noexcept {return document_;}
    const std::filesystem::path& path() const noexcept {return path_;}
    const std::filesystem::path& projectPath() const noexcept {return path_;}
    const std::string& diagnostic() const noexcept {return diagnostic_;}
    const std::string& lastDiagnostic() const noexcept {return diagnostic_;}

    // applyGraph is the single graph publication boundary.  It leaves both
    // document_ and InstanceGraph unchanged when normalization, validation, or
    // runtime preparation fails.
    bool applyGraph(const GraphSpec& candidate,std::string& why);
    bool applyGraph(const GraphSpec& candidate);

    // Node and edge editing uses stable descriptor keys, never positional
    // type/port/parameter tables.
    bool addNode(const std::string& key,InstanceID& id,float x,float y,std::string& why);
    bool addNode(const std::string& key,float x,float y,InstanceID& id,std::string& why);
    bool addNode(const std::string& key,InstanceID& id,std::string& why);
    bool addNode(const std::string& key,InstanceID& id);
    InstanceID addNode(const std::string& key,float x=0.0f,float y=0.0f);
    bool removeNode(InstanceID id,std::string& why);
    bool removeNode(InstanceID id);
    bool moveNode(InstanceID id,float x,float y,std::string& why);
    bool moveNode(InstanceID id,float x,float y);

    bool connect(InstanceID source,const std::string& sourcePort,
                 InstanceID target,const std::string& targetPort,std::string& why);
    bool connect(InstanceID source,const std::string& sourcePort,
                 InstanceID target,const std::string& targetPort);
    bool connect(InstanceID source,InstanceID target,
                 const std::string& sourcePort,const std::string& targetPort,std::string& why);
    bool connect(InstanceID source,InstanceID target,
                 const std::string& sourcePort,const std::string& targetPort);
    bool disconnect(InstanceID source,const std::string& sourcePort,
                    InstanceID target,const std::string& targetPort,std::string& why);
    bool disconnect(InstanceID source,const std::string& sourcePort,
                    InstanceID target,const std::string& targetPort);
    bool disconnect(InstanceID source,InstanceID target,
                    const std::string& sourcePort,const std::string& targetPort,std::string& why);
    bool disconnect(InstanceID source,InstanceID target,
                    const std::string& sourcePort,const std::string& targetPort);
    bool disconnect(InstanceID target,const std::string& inputPort,std::string& why);
    bool disconnect(InstanceID target,const std::string& inputPort);

    bool setParameter(InstanceID node,int parameter,float value,std::string& why);
    bool setParameter(InstanceID node,int parameter,float value);
    bool setParameter(InstanceID node,const std::string& parameter,float value,std::string& why);
    bool setParameter(InstanceID node,const std::string& parameter,float value);
    bool setText(InstanceID node,const std::string& textID,const std::string& value,
                 std::string& why);
    bool setText(InstanceID node,const std::string& textID,const std::string& value);

    bool select(InstanceID id,std::string& why);
    bool select(InstanceID id);
    void clearSelection() noexcept {selected_=0;}
    InstanceID selected() const noexcept {return selected_;}
    bool dirty() const noexcept {return cursor_!=savedCursor_;}
    bool canUndo() const noexcept {return cursor_>0;}
    bool canRedo() const noexcept {return cursor_<edits_.size();}
    bool undo(std::string& why) {return restoreEdit(false,why);}
    bool redo(std::string& why) {return restoreEdit(true,why);}
    bool playing() const noexcept {return playing_;}
    double sampleRate() const noexcept {return sampleRate_;}

    bool start(std::string& why);
    bool start();
    bool pollPlayback(std::string& why);
    void stop() noexcept;
    void panic() noexcept;

    // WasapiOutput invokes this with a WindowsStudio* context.  The callback
    // performs no model work: it only forwards to InstanceGraph::render.
    static void renderCallback(void* context,float* left,float* right,int frames) noexcept;
    void render(float* left,float* right,int frames) noexcept;

    // A deterministic, device-independent health check for GUI/startup smoke
    // tests.  It compiles the current document and renders one silent block.
    bool selfTest(std::string& why) const;
    bool selfTest() const;
};

} // namespace tri::win32
