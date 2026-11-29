# Steinberg VST 3 interfaces

This directory contains the interface headers used by Soundnet's VST3
instrument node. They come from [Steinberg's vst3_pluginterfaces repository](https://github.com/steinbergmedia/vst3_pluginterfaces/tree/4f547e8e102b47de4a8b8aaf343c73b700786372),
tag `v3.8.1_build_84`. SDK-root includes use relative paths so node builds
and standalone tests can include them without changing the SDK search path.

The MIT license is in [VST3-SDK-LICENSE.txt](../Resources/VST3-SDK-LICENSE.txt)
and ships in the node package's Resources directory.
