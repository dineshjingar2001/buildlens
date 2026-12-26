class Buildlens < Formula
  desc "Zero-dependency C++20 CLI tool for C++ build bottleneck & include-graph analysis"
  homepage "https://github.com/dineshjingar2001/buildlens"
  version "0.4.0"
  license "MIT"

  on_macos do
    url "https://github.com/dineshjingar2001/buildlens/releases/download/v0.4.0/buildlens-macos-arm64.tar.gz"
    sha256 "65444299782dc3f667fc474484ac0421f23c8fb59e29279e70415ccc4473ebdd"
  end

  on_linux do
    url "https://github.com/dineshjingar2001/buildlens/releases/download/v0.4.0/buildlens-linux-x86_64.tar.gz"
    sha256 "02f1f3f08953fc9c680eaec589faca94cc0de0d58568b5a57a9af0592a00bde7"
  end

  def install
    bin.install "buildlens"
    doc.install "README.md", "LICENSE"
  end

  test do
    assert_match version.to_s, shell_output("#{bin}/buildlens --version")
  end
end
