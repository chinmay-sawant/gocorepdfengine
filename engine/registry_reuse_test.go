package engine

import (
	"bytes"
	"os"
	"testing"

	"github.com/chinmay/gocorepdfengine/engine/doc"
	"github.com/chinmay/gocorepdfengine/engine/font"
)

const liberationSansRegularPath = "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"

func loadLiberationSans(t *testing.T) *font.Font {
	t.Helper()
	if _, err := os.Stat(liberationSansRegularPath); err != nil {
		t.Skipf("liberation sans regular not available at %s: %v", liberationSansRegularPath, err)
	}
	f, err := font.LoadFromPath(liberationSansRegularPath)
	if err != nil {
		t.Fatal(err)
	}
	return f
}

func TestGenerateDocumentSharedRegistryTwice(t *testing.T) {
	reg := font.NewRegistry()
	makeCfg := func(usedText string) DocumentConfig {
		return DocumentConfig{
			Mode: doc.ModePDF20 | doc.ModePDFA4 | doc.ModePDFUA2 | doc.ModeEmbedFonts,
			Pages: []PageContent{{
				Stream:    []byte("BT /F1 12 Tf 72 72 Td (Hello) Tj ET"),
				UsedFonts: map[string]bool{"Helvetica": true},
			}},
			UsedText:     usedText,
			FontRegistry: reg,
		}
	}

	out1, err := GenerateDocument(makeCfg("Hello"))
	if err != nil {
		t.Fatalf("first GenerateDocument: %v", err)
	}
	if len(out1) == 0 {
		t.Fatal("first GenerateDocument: empty output")
	}
	if !bytes.HasPrefix(out1, []byte("%PDF-2.0")) {
		t.Error("first output must start with %PDF-2.0")
	}

	out2, err := GenerateDocument(makeCfg("World"))
	if err != nil {
		t.Fatalf("second GenerateDocument with shared registry: %v", err)
	}
	if len(out2) == 0 {
		t.Fatal("second GenerateDocument: empty output")
	}
	if !bytes.HasPrefix(out2, []byte("%PDF-2.0")) {
		t.Error("second output must start with %PDF-2.0")
	}
}

func TestSubsetCacheAndReset(t *testing.T) {
	f := loadLiberationSans(t)

	f.AddChar('A')
	if err := f.GenerateSubset(); err != nil {
		t.Fatal(err)
	}
	if len(f.SubsetData) == 0 {
		t.Fatal("subset data is empty after first GenerateSubset")
	}
	first := append([]byte(nil), f.SubsetData...)

	f.ResetUsedChars()
	if n := len(f.UsedChars()); n != 0 {
		t.Fatalf("UsedChars after ResetUsedChars: got %d chars, want 0", n)
	}

	f.AddChar('A')
	if err := f.GenerateSubset(); err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(first, f.SubsetData) {
		t.Errorf("subset after reset and re-add differs: first %d bytes, second %d bytes", len(first), len(f.SubsetData))
	}
}

func TestCIDToGIDMapTrimmed(t *testing.T) {
	f := loadLiberationSans(t)

	f.ResetUsedChars()
	f.AddChar('A')
	m := f.BuildCIDToGIDMap()
	if len(m) != 132 {
		t.Errorf("BuildCIDToGIDMap for only 'A' (CID 65): got %d bytes, want 132", len(m))
	}
}
