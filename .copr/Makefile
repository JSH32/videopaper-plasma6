.PHONY: srpm

srpm:
	command -v rpmbuild >/dev/null || dnf -y install rpm-build tar gzip
	$(eval VERSION := $(shell awk '/^Version:/{print $$2}' packaging/videopaper-plasma6.spec))
	mkdir -p rpmbuild/SOURCES
	tar --exclude=.git --exclude=build --exclude=rpmbuild \
		--transform "s,^\.,videopaper-plasma6-$(VERSION)," \
		-czf rpmbuild/SOURCES/v$(VERSION).tar.gz .
	rpmbuild --define "_topdir $(CURDIR)/rpmbuild" --define "_srcrpmdir $(outdir)" -bs packaging/videopaper-plasma6.spec
