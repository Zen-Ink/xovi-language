ARCH ?= native
NFJ_PLUGIN_DELIVERY_TOOL ?= $(abspath ../../nfj/install.remarkable.nfj/scripts/publish-native-plugin.py)
XOVI_REPO ?= $(abspath ../external/xovi)
BUILD_DIR = $(CURDIR)/build/$(ARCH)
.PHONY: all package inspect serve install-repo
all:
	mkdir -p "$(BUILD_DIR)"
	python3 "$(XOVI_REPO)/util/xovigen.py" -o "$(BUILD_DIR)/xovi.cpp" -H "$(BUILD_DIR)/xovi.h" -m "$(BUILD_DIR)/manifest.json" --manifest-entry xovi-language.so --manifest-enabled true xovi-language.xovi
	qmake -o "$(BUILD_DIR)/Makefile" xovi-language.pro
	$(MAKE) -C "$(BUILD_DIR)"
package: all
	python3 ../scripts/normalize_package_manifest.py "$(BUILD_DIR)/manifest.json" $(ARCH) --binary "$(BUILD_DIR)/xovi-language.so"
	tar -czf "$(BUILD_DIR)/xovi-language.tar.gz" -C "$(BUILD_DIR)" manifest.json xovi-language.so

install-repo:
	@case "$(NFJ_INSTALL_REPO)" in /*) ;; *) echo 'NFJ_INSTALL_REPO must be absolute' >&2; exit 2;; esac
	@test -n "$(NFJ_PLUGIN_DELIVERY_TOOL)" || { echo 'NFJ_PLUGIN_DELIVERY_TOOL is required' >&2; exit 2; }
	@case "$(NFJ_PACKAGE_ARCH)" in armv7) arch=arm32;; aarch64) arch=aarch64;; *) echo 'NFJ_PACKAGE_ARCH must be armv7 or aarch64' >&2; exit 2;; esac; \
		bash ./build.sh "$$arch" package && \
		python3 "$(NFJ_PLUGIN_DELIVERY_TOOL)" --repo "$(NFJ_INSTALL_REPO)" --arch "$(NFJ_PACKAGE_ARCH)" --archive "$(CURDIR)/build/$$arch/xovi-language.tar.gz"

# Native host diagnostic, never writes preferences or loads device services.
inspect:
	mkdir -p build/native
	$(CXX) -fPIC tools/inspect.cpp $$(pkg-config --cflags --libs Qt5Core Qt5Qml) -o build/native/inspect

# Build the local IPC diagnostic; execution requires an explicit socket path.
serve:
	qmake -o build/native/serve/Makefile tools/serve.pro
	$(MAKE) -C build/native/serve
