#!/bin/bash
# vanetza_build.sh <vanetza.tar.gz> <out.deb>, as root in a trixie holding
# the packages "vanetza_build.sh deps" prints: socktap of Vanetza, the
# program that sends the CAMs of a station and prints those it receives,
# its position from gpsd, packed as one .deb by deb_build.sh, beside it.
# Run by cnt_v2x_trixie.sh in a build root; the tarball comes from
# get_distro/get_sources.sh. The patch below gives the CAM the speed and
# the heading of its position, 0 in socktap, and adds the application den:
# a DENM repeated to a circle around the event, every station in it
# forwarding it once, so heard beyond the reach of its sender.
DEPS="build-essential,cmake,patch,binutils,pkg-config,libboost-date-time-dev"
DEPS+=",libboost-program-options-dev,libboost-system-dev,libgeographiclib-dev"
DEPS+=",libcrypto++-dev,libssl-dev,libgps-dev"
# ldconfig is in /usr/sbin, not in the PATH a chroot inherits from a user
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
if [ "$1" = "deps" ]; then
  echo "${DEPS}"
  exit 0
fi
if [ $# -ne 2 ] || [ ! -r "$1" ]; then
  echo "ERROR: vanetza_build.sh <vanetza.tar.gz> <out.deb>"
  exit 1
fi
W=$(mktemp -d)
DEB_NAME=vanetza
. "$(dirname "$0")/deb_build.sh"
tar -C ${W} -xzf "$1" || { echo "ERROR: $1 does not unpack"; exit 1; }
SRC=${W}/vanetza
[ -f ${SRC}/CMakeLists.txt ] || { echo "ERROR: no vanetza/CMakeLists.txt in $1"; exit 1; }
cat > ${W}/socktap.patch << "EOF"
--- a/tools/socktap/CMakeLists.txt
+++ b/tools/socktap/CMakeLists.txt
@@ -10,6 +10,7 @@
     benchmark_application.cpp
     cam_application.cpp
     dcc_passthrough.cpp
+    den_application.cpp
     ethernet_device.cpp
     hello_application.cpp
     link_layer.cpp
--- a/tools/socktap/cam_application.cpp
+++ b/tools/socktap/cam_application.cpp
@@ -3,7 +3,9 @@
 #include <vanetza/asn1/cam.hpp>
 #include <vanetza/asn1/packet_visitor.hpp>
 #include <vanetza/facilities/cam_functions.hpp>
+#include <algorithm>
 #include <chrono>
+#include <cmath>
 #include <functional>
 #include <iostream>
 #include <stdexcept>
@@ -93,10 +95,16 @@
     cam.camParameters.highFrequencyContainer.present = HighFrequencyContainer_PR_basicVehicleContainerHighFrequency;
 
     BasicVehicleContainerHighFrequency& bvc = cam.camParameters.highFrequencyContainer.choice.basicVehicleContainerHighFrequency;
-    bvc.heading.headingValue = 0;
+    const double course = position.course.value().value();
+    const double speed = position.speed.value().value();
+    bvc.heading.headingValue = std::isfinite(course) ?
+        std::lround(std::fmod(std::fmod(course, 360.0) + 360.0, 360.0) * 10.0) % 3600 :
+        HeadingValue_unavailable;
     bvc.heading.headingConfidence = HeadingConfidence_equalOrWithinOneDegree;
 
-    bvc.speed.speedValue = 0;
+    bvc.speed.speedValue = std::isfinite(speed) ?
+        std::min(std::max(std::lround(speed * 100.0), 0L), 16382L) :
+        SpeedValue_unavailable;
     bvc.speed.speedConfidence = SpeedConfidence_equalOrWithinOneCentimeterPerSec;
 
     bvc.driveDirection = DriveDirection_forward;
--- a/tools/socktap/den_application.cpp
+++ b/tools/socktap/den_application.cpp
@@ -0,0 +1,141 @@
+#include "den_application.hpp"
+#include <vanetza/asn1/denm.hpp>
+#include <vanetza/asn1/packet_visitor.hpp>
+#include <vanetza/btp/ports.hpp>
+#include <vanetza/common/its_aid.hpp>
+#include <vanetza/facilities/cam_functions.hpp>
+#include <vanetza/geonet/areas.hpp>
+#include <chrono>
+#include <functional>
+#include <iostream>
+#include <stdexcept>
+
+using namespace vanetza;
+using namespace vanetza::facilities;
+using namespace std::chrono;
+
+DenApplication::DenApplication(PositionProvider& positioning, Runtime& rt) :
+    positioning_(positioning), runtime_(rt), interval_(seconds(1))
+{
+}
+
+void DenApplication::set_station_id(std::uint32_t station_id)
+{
+    station_id_ = station_id;
+}
+
+void DenApplication::set_cause(unsigned cause)
+{
+    cause_ = cause;
+    runtime_.cancel(this);
+    if (cause_) {
+        schedule_timer();
+    }
+}
+
+void DenApplication::set_interval(Clock::duration interval)
+{
+    interval_ = interval;
+    if (cause_) {
+        runtime_.cancel(this);
+        schedule_timer();
+    }
+}
+
+void DenApplication::set_radius(unsigned metres)
+{
+    radius_ = metres;
+}
+
+DenApplication::PortType DenApplication::port()
+{
+    return btp::ports::DENM;
+}
+
+void DenApplication::schedule_timer()
+{
+    runtime_.schedule(interval_, std::bind(&DenApplication::on_timer, this, std::placeholders::_1), this);
+}
+
+// one line a DENM, for the programs that read the output
+void DenApplication::indicate(const DataIndication&, UpPacketPtr packet)
+{
+    asn1::PacketVisitor<asn1::Denm> visitor;
+    std::shared_ptr<const asn1::Denm> denm = boost::apply_visitor(visitor, *packet);
+    if (!denm) {
+        std::cout << "Received DENM broken" << std::endl;
+        return;
+    }
+    const ManagementContainer_t& mgmt = (*denm)->denm.management;
+    if (mgmt.actionID.originatingStationID == station_id_) {
+        return;
+    }
+    long cause = (*denm)->denm.situation ? (*denm)->denm.situation->eventType.causeCode : -1;
+    std::cout << "Received DENM station " << mgmt.actionID.originatingStationID
+              << " cause " << cause
+              << " latitude " << mgmt.eventPosition.latitude
+              << " longitude " << mgmt.eventPosition.longitude << std::endl;
+}
+
+void DenApplication::on_timer(Clock::time_point)
+{
+    schedule_timer();
+    if (!have_event_) {
+        auto position = positioning_.position_fix();
+        if (!has_horizontal_position(position)) {
+            std::cerr << "Skip DENM generation without position fix" << std::endl;
+            return;
+        }
+        event_ = position;
+        have_event_ = true;
+        detection_ms_ = duration_cast<milliseconds>(runtime_.now().time_since_epoch()).count();
+    }
+
+    vanetza::asn1::Denm message;
+    ItsPduHeader_t& header = message->header;
+    header.protocolVersion = 2;
+    header.messageID = ItsPduHeader__messageID_denm;
+    header.stationID = station_id_;
+
+    ManagementContainer_t& mgmt = message->denm.management;
+    mgmt.actionID.originatingStationID = station_id_;
+    mgmt.actionID.sequenceNumber = 1;
+    const std::uint64_t now_ms = duration_cast<milliseconds>(runtime_.now().time_since_epoch()).count();
+    asn_uint642INTEGER(&mgmt.detectionTime, detection_ms_);
+    asn_uint642INTEGER(&mgmt.referenceTime, now_ms);
+    copy(event_, mgmt.eventPosition);
+    mgmt.stationType = StationType_passengerCar;
+
+    message->denm.situation = vanetza::asn1::allocate<SituationContainer_t>();
+    SituationContainer_t& situation = *message->denm.situation;
+    situation.informationQuality = 1;
+    situation.eventType.causeCode = cause_;
+    situation.eventType.subCauseCode = 0;
+
+    std::string error;
+    if (!message.validate(error)) {
+        throw std::runtime_error("Invalid DENM: " + error);
+    }
+
+    DownPacketPtr packet { new DownPacket() };
+    packet->layer(OsiLayer::Application) = std::move(message);
+
+    geonet::Area area;
+    geonet::Circle circle;
+    circle.r = radius_ * units::si::meters;
+    area.shape = circle;
+    area.position.latitude = event_.latitude;
+    area.position.longitude = event_.longitude;
+    area.angle = units::Angle(0.0 * units::degree);
+
+    DataRequest request;
+    request.its_aid = aid::DEN;
+    request.transport_type = geonet::TransportType::GBC;
+    request.destination = area;
+    request.communication_profile = geonet::CommunicationProfile::ITS_G5;
+
+    auto confirm = Application::request(request, std::move(packet));
+    if (!confirm.accepted()) {
+        throw std::runtime_error("DEN application data request failed");
+    }
+}
--- a/tools/socktap/den_application.hpp
+++ b/tools/socktap/den_application.hpp
@@ -0,0 +1,38 @@
+#ifndef DEN_APPLICATION_HPP_CLOONIX
+#define DEN_APPLICATION_HPP_CLOONIX
+
+#include "application.hpp"
+#include <vanetza/common/clock.hpp>
+#include <vanetza/common/position_fix.hpp>
+#include <vanetza/common/position_provider.hpp>
+#include <vanetza/common/runtime.hpp>
+
+// A DEN application: a DENM of one cause repeated over GeoNetworking
+// broadcast to a circle around the event, every DENM received printed.
+class DenApplication : public Application
+{
+public:
+    DenApplication(vanetza::PositionProvider& positioning, vanetza::Runtime& rt);
+    PortType port() override;
+    void indicate(const DataIndication&, UpPacketPtr) override;
+    void set_station_id(std::uint32_t station_id);
+    void set_cause(unsigned cause);
+    void set_interval(vanetza::Clock::duration);
+    void set_radius(unsigned metres);
+
+private:
+    void schedule_timer();
+    void on_timer(vanetza::Clock::time_point);
+
+    vanetza::PositionProvider& positioning_;
+    vanetza::Runtime& runtime_;
+    vanetza::Clock::duration interval_;
+    std::uint32_t station_id_ = 1;
+    unsigned cause_ = 0;
+    unsigned radius_ = 1000;
+    bool have_event_ = false;
+    vanetza::PositionFix event_;
+    std::uint64_t detection_ms_ = 0;
+};
+
+#endif /* DEN_APPLICATION_HPP_CLOONIX */
--- a/tools/socktap/main.cpp
+++ b/tools/socktap/main.cpp
@@ -1,6 +1,7 @@
 #include "ethernet_device.hpp"
 #include "benchmark_application.hpp"
 #include "cam_application.hpp"
+#include "den_application.hpp"
 #include "hello_application.hpp"
 #include "link_layer.hpp"
 #include "positioning.hpp"
@@ -41,7 +42,10 @@
         ("print-rx-cam", "Print received CAMs")
         ("print-tx-cam", "Print generated CAMs")
         ("benchmark", "Enable benchmarking")
-        ("applications,a", po::value<std::vector<std::string>>()->default_value({"ca"}, "ca")->multitoken(), "Run applications [ca,hello,benchmark]")
+        ("applications,a", po::value<std::vector<std::string>>()->default_value({"ca"}, "ca")->multitoken(), "Run applications [ca,hello,benchmark,den]")
+        ("denm-cause", po::value<unsigned>()->default_value(0), "DENM cause code sent repeatedly from the first position fix, 0 to only receive.")
+        ("denm-interval", po::value<unsigned>()->default_value(1000), "DENM repetition interval in milliseconds.")
+        ("denm-radius", po::value<unsigned>()->default_value(1000), "Radius in metres of the circle the DENM is broadcast to.")
         ("non-strict", "Set MIB parameter ItsGnSnDecapResultHandling to NON_STRICT")
     ;
     add_positioning_options(options);
@@ -122,6 +126,11 @@
         mib.itsGnLocalGnAddr.is_manually_configured(true);
         mib.itsGnLocalAddrConfMethod = geonet::AddrConfMethod::Managed;
         mib.itsGnSecurity = false;
+        // CBF forwards again a packet coming back after its timer, SIMPLE detects duplicates
+        mib.itsGnAreaForwardingAlgorithm = geonet::BroadcastForwarding::SIMPLE;
+        // the rate of a sender is measured between two packets: a CAM and a DENM of
+        // the same millisecond would stop its forwarding, no limit
+        mib.itsGnMaxPacketDataRate = std::numeric_limits<decltype(mib.itsGnMaxPacketDataRate)>::max();
         if (vm.count("non-strict")) {
             mib.itsGnSnDecapResultHandling = vanetza::geonet::SecurityDecapHandling::Non_Strict;
         }
@@ -162,6 +171,15 @@
                 ca->print_received_message(vm.count("print-rx-cam") > 0);
                 ca->print_generated_message(vm.count("print-tx-cam") > 0);
                 apps.emplace(app_name, std::move(ca));
+            } else if (app_name == "den") {
+                std::unique_ptr<DenApplication> den {
+                    new DenApplication(*positioning, trigger.runtime())
+                };
+                den->set_station_id(vm["station-id"].as<unsigned>());
+                den->set_radius(vm["denm-radius"].as<unsigned>());
+                den->set_interval(std::chrono::milliseconds(vm["denm-interval"].as<unsigned>()));
+                den->set_cause(vm["denm-cause"].as<unsigned>());
+                apps.emplace(app_name, std::move(den));
             } else if (app_name == "hello") {
                 std::unique_ptr<HelloApplication> hello {
                     new HelloApplication(io_context, std::chrono::milliseconds(800))
EOF
step "patch" "cd ${SRC} && patch -p1 < ${W}/socktap.patch"
step "cmake" "cmake -S ${SRC} -B ${W}/build -DCMAKE_BUILD_TYPE=Release -DBUILD_SOCKTAP=ON"
step "make" "make -C ${W}/build -j$(nproc) socktap"
mkdir -p ${W}/pkg/usr/bin
cp ${W}/build/bin/socktap ${W}/pkg/usr/bin/ || { echo "ERROR: no socktap built"; exit 1; }
deb_pack ${W}/pkg $(date -d "@$(stat -c %Y ${SRC}/CMakeLists.txt)" +%Y.%m.%d) net "$2" \
  "socktap of Vanetza, the ETSI ITS-G5 stack: CAMs and DENMs sent and received" \
  "Compiled by vm_create/cnt_kvm_demo/vanetza_build.sh from the vanetza tree of the local mirror, Debian trixie carrying no vanetza; its CAMs carry the speed and the heading of its position, its DENMs are forwarded over the stations of their area."
rm -rf ${W}
