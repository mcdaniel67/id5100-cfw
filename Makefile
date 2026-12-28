.DEFAULT_GOAL := help
ANDROID_HOME ?= $(HOME)/Android/Sdk
GRADLE = cd android && ANDROID_HOME="$(ANDROID_HOME)" ./gradlew $(GRADLE_FLAGS)

.PHONY: help android android-check frames-check c5-check aprs-check source-check check
help:
	@echo "make android           Build the debug APK"
	@echo "make android-check     Compare browser fixtures and run tests, lint and detekt"
	@echo "make c5-check          Test the XIAO bridge on the host"
	@echo "make aprs-check        Test MAIN, settings, platform, service and UI on the host"
	@echo "make check             Run all of the above and source hygiene checks"

android:
	$(GRADLE) assembleDebug

frames-check:
	@node android/tools/make_golden.mjs | cmp - android/app/src/test/resources/golden_frames.json

android-check: frames-check
	$(GRADLE) assembleDebug testDebugUnitTest lintDebug detekt

c5-check:
	$(MAKE) -C hardware/xiao-kiss host-check

aprs-check:
	$(MAKE) -C target host-check
	$(MAKE) -C target/settings check
	$(MAKE) -C target/platform host-check
	$(MAKE) -C target/service host-check
	$(MAKE) -C target/ui check

source-check:
	python3 tools/check_repo.py
	python3 -m unittest discover -s tests
	python3 -m unittest discover -s tools -p test_wirecodec.py

check: source-check aprs-check c5-check android-check
