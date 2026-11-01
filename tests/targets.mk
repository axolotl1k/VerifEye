# Included by the root Makefile. Host tests run inside the existing build image.
.PHONY: test coverage clean-tests
test:
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace $(USER_FLAG) $(IMAGE) make -f tests/Makefile test
coverage:
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace $(USER_FLAG) $(IMAGE) make -f tests/Makefile coverage
clean-tests:
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace $(USER_FLAG) $(IMAGE) make -f tests/Makefile clean-host
