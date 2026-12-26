package main

import (
	"fmt"
	"net"
	"net/http"
	"os"
	"strconv"
	"strings"
)

func main() {
	l, e := net.Listen("tcp", "127.0.0.1:0")
	if e != nil {
		panic(e)
	}
	fmt.Println("http://" + l.Addr().String())
	os.Stdout.Sync()
	http.Serve(l, http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		n, e := strconv.Atoi(strings.TrimPrefix(r.URL.Path, "/"))
		if e != nil {
			http.Error(w, "invalid", 400)
			return
		}
		fmt.Fprint(w, n*3+7)
	}))
}
