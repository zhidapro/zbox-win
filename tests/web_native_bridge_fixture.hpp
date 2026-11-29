#pragma once
#include "../src/plugin_manifest.hpp"
inline zbox::PluginManifest WebBridgeFixtureManifest(){
    zbox::PluginManifest manifest;manifest.id="example.web-bridge-fixture";manifest.runtime="native";manifest.version="1.0.0";
    manifest.actions={{"dirty","Synthetic dirty",{{"value",{"",true}}},{{"status",""}},false,false},
                      {"clipboard","Synthetic clipboard",{},{{"status",""}},false,false}};
    return manifest;
}
