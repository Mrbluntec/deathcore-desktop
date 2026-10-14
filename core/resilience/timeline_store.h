#pragma once
#include "../timeline/timeline.h"
#include "snapshot_store.h"
namespace dcore { using TimelineStore = SnapshotStore<Timeline>; }
