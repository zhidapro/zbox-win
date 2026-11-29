#pragma once
// Calls navigate only after script registration succeeds and provides an ID.
template<class Navigate> bool JsonFixtureAfterBridge(bool success, bool hasId, Navigate navigate) {
    if(!success || !hasId)return false;
    return navigate();
}
