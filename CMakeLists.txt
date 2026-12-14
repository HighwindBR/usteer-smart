cmake_minimum_required(VERSION 3.10)
INCLUDE (CheckIncludeFiles)
INCLUDE(FindPkgConfig)

PROJECT(usteerd C)

IF("${CMAKE_SYSTEM_NAME}" MATCHES "Linux" AND NOT NL_CFLAGS)
  FIND_PROGRAM(PKG_CONFIG pkg-config)
  IF(PKG_CONFIG)
    EXECUTE_PROCESS(
		COMMAND pkg-config --silence-errors --cflags libnl-tiny
		OUTPUT_VARIABLE NL_CFLAGS
		OUTPUT_STRIP_TRAILING_WHITESPACE)
    EXECUTE_PROCESS(
		COMMAND pkg-config --silence-errors --libs libnl-tiny
		OUTPUT_VARIABLE NL_LIBS
		OUTPUT_STRIP_TRAILING_WHITESPACE)
  ENDIF()
ENDIF()

CHECK_INCLUDE_FILES(pcap/pcap.h HAVE_PCAP_H)
IF(NOT HAVE_PCAP_H)
	UNSET(HAVE_PCAP_H CACHE)
	MESSAGE(FATAL_ERROR "pcap/pcap.h is not found")
ENDIF()

SET(SOURCES main.c local_node.c node.c sta.c policy.c ubus.c remote.c parse.c netifd.c timeout.c event.c measurement.c band_steering.c diagnostics.c correlation.c quality.c)

IF(NL_CFLAGS)
	ADD_DEFINITIONS(${NL_CFLAGS})
	SET(SOURCES ${SOURCES} nl80211.c)
ENDIF()

ADD_DEFINITIONS(-Os -Wall -Werror --std=gnu99 -g3 -Wmissing-declarations)

FIND_LIBRARY(libjson NAMES json-c json)
ADD_EXECUTABLE(usteerd ${SOURCES})
ADD_EXECUTABLE(fakeap fakeap.c timeout.c)

TARGET_LINK_LIBRARIES(usteerd ubox ubus blobmsg_json
			${LIBS_EXTRA} ${libjson} ${NL_LIBS})
TARGET_LINK_LIBRARIES(fakeap ubox ubus)

ADD_EXECUTABLE(ap-monitor monitor.c parse.c)
TARGET_LINK_LIBRARIES(ap-monitor ubox pcap blobmsg_json)

SET(CMAKE_INSTALL_PREFIX /usr)

INSTALL(TARGETS usteerd
	RUNTIME DESTINATION sbin
)

# Observer integration laboratory only: never part of ALL or INSTALL.
# Explicit lab CLI only; no production activation, package or install rule.
OPTION(USTEER_OBSERVER_LAB "Expose a non-installable Observer lab target" OFF)
IF(USTEER_OBSERVER_LAB)
    ADD_EXECUTABLE(usteerd-observer-lab EXCLUDE_FROM_ALL
        ${SOURCES}
        observer/normalize.c observer/history.c observer/r24_input.c
        observer/candidates.c observer/decision.c observer/snapshot.c
        observer/registry.c observer/lifetime.c observer/coverage.c observer/daemon_lifetime.c observer/session.c observer/request.c observer/discovery.c observer/completed.c observer/scope.c
        observer/assembly.c observer/continuity.c observer/coordinator.c
        observer/lease_gate.c observer/lease_coordinator.c observer/runtime_owner.c)
    TARGET_COMPILE_DEFINITIONS(usteerd-observer-lab PRIVATE USTEER_OBSERVER_LAB=1 USTEER_OBSERVER_RUNTIME_ONLY=1)
    TARGET_LINK_LIBRARIES(usteerd-observer-lab ubox ubus blobmsg_json
        ${LIBS_EXTRA} ${libjson} ${NL_LIBS})
ENDIF()
