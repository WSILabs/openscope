// pkg-config-static runs `pkg-config --static <args>`. libopentile/build.sh
// points PKG_CONFIG at it so cgo compiles against the codecs' static
// variants (e.g. -DOPJ_STATIC, -DJXL_STATIC_DEFINE), letting
// libopentile_static.a link against their static archives. (Go executes
// PKG_CONFIG directly, so it must be a real executable, not a script.)
package main

import (
	"os"
	"os/exec"
)

func main() {
	cmd := exec.Command("pkg-config", append([]string{"--static"}, os.Args[1:]...)...)
	cmd.Stdin, cmd.Stdout, cmd.Stderr = os.Stdin, os.Stdout, os.Stderr
	if err := cmd.Run(); err != nil {
		if ee, ok := err.(*exec.ExitError); ok {
			os.Exit(ee.ExitCode())
		}
		os.Exit(1)
	}
}
