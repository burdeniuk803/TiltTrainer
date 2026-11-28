GCOV ?= gcov
FIRMWARE_ARGS ?=
IMAGE ?= tilttrainer-lab3-build:local

.PHONY: image build clean test coverage sanitize test-linux coverage-linux

image:
	docker build -t $(IMAGE) docker

build: image
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace \
		--user "$(shell id -u):$(shell id -g)" $(IMAGE) \
		make -C firmware all $(FIRMWARE_ARGS)

clean:
	$(MAKE) -C firmware clean


test:
	python3 tools/check_project.py
	$(MAKE) -C tests test
coverage:
	$(MAKE) -C tests coverage GCOV="$(GCOV)"
sanitize:
	$(MAKE) -C tests sanitize
test-linux: image
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace --user "$(shell id -u):$(shell id -g)" $(IMAGE) make test
coverage-linux: image
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace --user "$(shell id -u):$(shell id -g)" $(IMAGE) make coverage GCOV=gcov

.PHONY: build-lab3 build-diagnostic
build-lab3:
	$(MAKE) build FIRMWARE_ARGS="RTOS=0 BUILD_DIR=build-lab3-compare"
build-diagnostic:
	$(MAKE) build FIRMWARE_ARGS="DIAG=$(DIAG) BUILD_DIR=build-diag$(DIAG)"
