GCOV ?= gcov
FIRMWARE_ARGS ?= RTOS=1 QP=1 TICK_HZ=1000 STACK_CHECK=2 BUILD_DIR=build-product OPT="-Oz -flto"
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

QP_SOURCE = firmware/Middlewares/qpc
.PHONY: test-motion
test: test-motion
test-motion:
	mkdir -p tests/build
	$(CC) -std=c11 -O1 -Wall -Wextra -Werror -DTT_RTOS=1 -DTT_WOKWI=1 \
	    -Itests/ao -Ifirmware/App -Ifirmware/Board -Ifirmware/Trainer -Ifirmware/Sensors \
	    -I$(QP_SOURCE)/ports/posix-qv -I$(QP_SOURCE)/include tests/ao/test_motion.c \
	    firmware/App/motion.c firmware/Sensors/mpu6050.c $(QP_SOURCE)/src/qf/qep_hsm.c \
	    -o tests/build/test_motion_ao
	./tests/build/test_motion_ao
