// Single GLINK worker. No lifecycle start or hardware access on load.
#define WPSS_VERSION 17
#define T733_ATH_QUERIES
#include "AthRunner.h"
namespace t733::glink {
template RunState AthRunner::poll<Io>(Io &,const WpssState &,const WpssState &,const Probe &,uint64_t);
template Action QueryChannel::poll<Io>(Io &,const WpssState &,const WpssState &,const Probe &);
}
