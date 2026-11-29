# Homebrew formula template for visionik/homebrew-tap (Formula/sdl-kitty.rb).
#
# After tagging a GitHub release (e.g. `git tag v0.5.0 && git push --tags`),
# copy this file into https://github.com/visionik/homebrew-tap as
# `Formula/sdl-kitty.rb` and fill in the version + SHA256SUMS from the release.
#
# Users install with:
#   brew install visionik/tap/sdl-kitty
# Or build latest main right now (even before the first tagged release):
#   brew install --HEAD visionik/tap/sdl-kitty
class SdlKitty < Formula
  desc "Run SDL3/SDL2 apps (MAME, FFplay, Dear ImGui) inside Kitty-graphics terminals"
  homepage "https://github.com/visionik/sdl-kitty"
  license "Zlib"
  version "0.7.1"

  # Prebuilt relocatable tarballs from GitHub Releases (fast, no compile needed).
  # Update version + sha256 values from the release SHA256SUMS file.
  on_macos do
    if Hardware::CPU.arm?
      url "https://github.com/visionik/sdl-kitty/releases/download/v#{version}/sdl-kitty-#{version}-darwin-arm64.tar.gz"
      sha256 "598973618a8b55ae6666279bc8e24ed706e72775060f832b55f46faa8f693eff"
    else
      url "https://github.com/visionik/sdl-kitty/releases/download/v#{version}/sdl-kitty-#{version}-darwin-x86_64.tar.gz"
      sha256 "843bc02e7eeb0529e104f8c2866fd3245599bb7eccfa7aa64ffbf8fef2e1c595"
    end
  end

  on_linux do
    if Hardware::CPU.arm?
      url "https://github.com/visionik/sdl-kitty/releases/download/v#{version}/sdl-kitty-#{version}-linux-arm64.tar.gz"
      sha256 "212a4aac8c6caaf90867e1ee415c9c44f31b336cf2a601004e11022f8508d45b"
    else
      url "https://github.com/visionik/sdl-kitty/releases/download/v#{version}/sdl-kitty-#{version}-linux-x86_64.tar.gz"
      sha256 "a735a0922d97b8094e9489d6d6444abf157ee6ebc32d394059943aa8e1ff0597"
    end
  end

  head do
    url "https://github.com/visionik/sdl-kitty.git", branch: "main"
    depends_on "cmake" => :build
    depends_on "ninja" => :build
  end

  def install
    if build.head?
      system "cmake", "-S", ".", "-B", "build", "-G", "Ninja",
             "-DCMAKE_BUILD_TYPE=Release",
             "-DSDL_UNIX_CONSOLE_BUILD=ON",
             "-DSDL_X11=OFF",
             "-DSDL_WAYLAND=OFF",
             "-DSDL_KITTY_RELOCATABLE=ON",
             "-DSDL_KITTY_BUILD_SDL_TESTS=OFF",
             *std_cmake_args
      system "cmake", "--build", "build"
      system "cmake", "--install", "build"
    else
      # Prebuilt tarball already has bin/sdlk, lib/sdl-kitty/, share/sdl-kitty/
      prefix.install Dir["*"]
    end
  end

  def caveats
    <<~EOS
      Run the quick setup wizard (checks your terminal, optionally installs MAME
      and free legal arcade ROMs from mamedev.org):
        sdlk setup

      Or jump straight in:
        sdlk demo                  # bundled demos (fireworks, Dear ImGui, mouse_paint)
        sdlk mame-roms             # download free arcade ROMs from mamedev.org
        sdlk mame robby            # play Robby Roto in your terminal
        sdlk doctor                # verify Kitty graphics & keyboard support

      Requires a Kitty-graphics-capable terminal: Ghostty, Kitty, WezTerm, iTerm2, or Rex.
    EOS
  end

  test do
    assert_match "sdlk", shell_output("#{bin}/sdlk --version")
    assert_predicate lib/"sdl-kitty", :directory?
    assert_predicate share/"sdl-kitty/terminals.toml", :exist?
    assert_predicate share/"sdl-kitty/sdl-kitty.toml", :exist?
  end
end
