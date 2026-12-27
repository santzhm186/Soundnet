#pragma once
#import <Foundation/Foundation.h>
#include "MidiClip.hpp"
#include "NoteModel.hpp"
#include "GraphSpec.hpp"
#include "../platform/ProjectResources.h"

namespace triassets {
// The portable dictionary contains the original SMF and/or an evaluated pitch map.
// All parsing, model loading, and memory allocation take place off the render thread.
NSDictionary *importAsset(NSString *kind, NSURL *url, NSString **why);
NSDictionary *encodeClipAsset(NSString *name, const tri::MidiClip &clip, NSString **why);
bool decode(NSDictionary *assets, tri::MidiClip &clip, tri::NoteModel &model, NSString **why);
bool decodeGraph(NSDictionary *document, tri::GraphSpec &graph, NSString **why,
                 bool decodeAssets=true, bool allowUnknownNodes=false,
                 std::vector<tri::Diagnostic> *diagnostics=nullptr,
                 const tri::GraphSpec *preparedGraph=nullptr,
                 NSDictionary *preparedDocument=nil);
// Upgrade a v3 document to the canonical v4 shape: nodeKey, stable parameter
// keys, stable port IDs. Unknown nodes and their edges are preserved verbatim.
NSDictionary *canonicalGraph(NSDictionary *document, NSString **why);
// Disk project manifests are v5/v6 inputs and v6 outputs. readProject resolves
// them to a self-contained v4 graph; writeProject always writes v6 plus a sibling
// .assets directory, using relative refs and an atomic manifest replacement.
// Opaque graph fields are retained where the migration path can preserve them;
// absolute paths are never written as asset references.
NSURL *autosaveURL();
NSDictionary *readProject(NSURL *url, NSString **why);
bool writeProject(NSDictionary *document, NSURL *url, NSString **why);
bool validate(NSDictionary *assets, NSString **why);
}
