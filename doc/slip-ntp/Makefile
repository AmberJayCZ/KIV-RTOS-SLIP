all: dokumentace diagrams setup

dokumentace: dokumentace.pdf

dokumentace.pdf: diagrams setup
	latexmk dokumentace.tex --pdf --halt-on-error -f -pdflatex

DIAGRAM_SRC := $(wildcard ./diagrams/*.puml)
DIAGRAM_EPS := $(patsubst ./diagrams/%.puml,./img/generated/%.eps,$(DIAGRAM_SRC))

diagrams: $(DIAGRAM_EPS)

./img/generated/%.eps: ./diagrams/%.puml | ./img/generated/
	plantuml -pipe -theme plain --eps < $< > $@

setup: ./img/generated/

./img/generated/:
	mkdir -p ./img/generated/

.PHONY: all dokumentace diagrams
