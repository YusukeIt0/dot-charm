// Package watchpair binds an explicit USB installation to its own Mac.
// Both certificates are generated locally. Only the client key enters the watch.
package watchpair

import (
	"bytes"
	"crypto/ecdsa"
	"crypto/elliptic"
	"crypto/rand"
	"crypto/tls"
	"crypto/x509"
	"crypto/x509/pkix"
	"encoding/json"
	"encoding/pem"
	"errors"
	"math/big"
	"os"
	"path/filepath"
	"regexp"
	"strings"
	"time"
)

const Size = 256 + 1024 + 1024 + 512
const AtlasSize = 13 * 192 * 208 * 2

var bad = errors.New("invalid watch pairing")
var name = regexp.MustCompile(`^[a-z0-9]([a-z0-9-]{0,61}[a-z0-9])?$`)

func ValidHost(host string) bool {
	if len(host) > 253 || !strings.HasSuffix(host, ".ts.net") {
		return false
	}
	for _, label := range strings.Split(host, ".") {
		if !name.MatchString(label) {
			return false
		}
	}
	return true
}

type Pair struct {
	Host, Board                                string
	Root, Server, ServerKey, Client, ClientKey []byte
}

func certificate(host string, parent *x509.Certificate, signer *ecdsa.PrivateKey, usage x509.ExtKeyUsage) (*x509.Certificate, *ecdsa.PrivateKey, error) {
	key, e := ecdsa.GenerateKey(elliptic.P256(), rand.Reader)
	if e != nil {
		return nil, nil, e
	}
	serial, e := rand.Int(rand.Reader, new(big.Int).Lsh(big.NewInt(1), 128))
	if e != nil {
		return nil, nil, e
	}
	now := time.Now()
	cert := &x509.Certificate{SerialNumber: serial, Subject: pkix.Name{CommonName: "Dot charm"}, NotBefore: now.Add(-24 * time.Hour), NotAfter: now.AddDate(15, 0, 0), KeyUsage: x509.KeyUsageDigitalSignature, BasicConstraintsValid: true}
	if parent == nil {
		cert.IsCA = true
		cert.KeyUsage |= x509.KeyUsageCertSign
		parent = cert
		signer = key
	} else {
		cert.ExtKeyUsage = []x509.ExtKeyUsage{usage}
		if usage == x509.ExtKeyUsageServerAuth {
			cert.DNSNames = []string{host}
		}
	}
	der, e := x509.CreateCertificate(rand.Reader, cert, parent, key.Public(), signer)
	if e != nil {
		return nil, nil, e
	}
	parsed, e := x509.ParseCertificate(der)
	return parsed, key, e
}
func create(host, id string) (*Pair, error) {
	if !ValidHost(host) || id == "" {
		return nil, bad
	}
	root, signer, e := certificate(host, nil, nil, 0)
	if e != nil {
		return nil, e
	}
	server, sk, e := certificate(host, root, signer, x509.ExtKeyUsageServerAuth)
	if e != nil {
		return nil, e
	}
	client, ck, e := certificate(host, root, signer, x509.ExtKeyUsageClientAuth)
	if e != nil {
		return nil, e
	}
	s, e := x509.MarshalECPrivateKey(sk)
	if e != nil {
		return nil, e
	}
	c, e := x509.MarshalECPrivateKey(ck)
	if e != nil {
		return nil, e
	}
	cert := func(der []byte) []byte { return pem.EncodeToMemory(&pem.Block{Type: "CERTIFICATE", Bytes: der}) }
	key := func(der []byte) []byte { return pem.EncodeToMemory(&pem.Block{Type: "EC PRIVATE KEY", Bytes: der}) }
	return &Pair{host, id, cert(root.Raw), cert(server.Raw), key(s), cert(client.Raw), key(c)}, nil
}
func (p *Pair) Slot() ([]byte, error) {
	if !ValidHost(p.Host) {
		return nil, bad
	}
	b := make([]byte, Size)
	for _, part := range []struct{ out, in []byte }{{b[:256], []byte(p.Host)}, {b[256:1280], p.Root}, {b[1280:2304], p.Client}, {b[2304:], p.ClientKey}} {
		if len(part.in) == 0 || len(part.in) >= len(part.out) {
			return nil, bad
		}
		copy(part.out, part.in)
	}
	return b, nil
}
func (p *Pair) TLS() (*tls.Config, error) {
	roots := x509.NewCertPool()
	if !ValidHost(p.Host) || !roots.AppendCertsFromPEM(p.Root) {
		return nil, bad
	}
	server, e := tls.X509KeyPair(p.Server, p.ServerKey)
	if e != nil {
		return nil, bad
	}
	client, e := tls.X509KeyPair(p.Client, p.ClientKey)
	if e != nil {
		return nil, bad
	}
	for _, v := range []struct {
		pair  tls.Certificate
		usage x509.ExtKeyUsage
		host  string
	}{{server, x509.ExtKeyUsageServerAuth, p.Host}, {client, x509.ExtKeyUsageClientAuth, ""}} {
		leaf, e := x509.ParseCertificate(v.pair.Certificate[0])
		if e != nil {
			return nil, bad
		}
		if _, e = leaf.Verify(x509.VerifyOptions{Roots: roots, DNSName: v.host, KeyUsages: []x509.ExtKeyUsage{v.usage}}); e != nil {
			return nil, bad
		}
	}
	return &tls.Config{Certificates: []tls.Certificate{server}, ClientCAs: roots, ClientAuth: tls.RequireAndVerifyClientCert, MinVersion: tls.VersionTLS12, SessionTicketsDisabled: true, VerifyConnection: func(cs tls.ConnectionState) error {
		if len(cs.PeerCertificates) != 1 || !bytes.Equal(cs.PeerCertificates[0].Raw, client.Certificate[0]) {
			return bad
		}
		return nil
	}}, nil
}

func Write(dir, file string, data []byte) error {
	fi, e := os.Lstat(dir)
	if e != nil || !fi.IsDir() || fi.Mode().Perm()&0077 != 0 {
		return bad
	}
	f, e := os.CreateTemp(dir, ".pair-")
	if e != nil {
		return e
	}
	defer os.Remove(f.Name())
	_, e = f.Write(data)
	if e == nil {
		e = f.Sync()
	}
	if ce := f.Close(); ce != nil || e != nil {
		return bad
	}
	return os.Rename(f.Name(), filepath.Join(dir, file))
}
func read(dir, file string) ([]byte, error) {
	path := filepath.Join(dir, file)
	st, e := os.Lstat(path)
	if e != nil {
		return nil, e
	}
	if !st.Mode().IsRegular() || st.Size() > 16384 || st.Mode().Perm()&0077 != 0 {
		return nil, bad
	}
	return os.ReadFile(path)
}
func Load(dir string) (*Pair, error) {
	b, e := read(dir, "watch.json")
	if e != nil {
		return nil, e
	}
	var p Pair
	if json.Unmarshal(b, &p) != nil || !ValidHost(p.Host) || p.Board == "" {
		return nil, bad
	}
	return &p, nil
}

// Inspect never enrolls a board. An update never replaces a different pairing.
func ForUSB(dir, id string, write bool) ([]byte, error) {
	p, e := Load(dir)
	if e == nil {
		if p.Board != id {
			return nil, bad
		}
		if _, e = p.TLS(); e != nil {
			return nil, e
		}
		return p.Slot()
	}
	if !os.IsNotExist(e) {
		return nil, e
	}
	host, e := read(dir, "watch-host")
	if os.IsNotExist(e) {
		return nil, nil
	}
	if e != nil || !ValidHost(string(host)) {
		return nil, bad
	}
	if !write {
		return make([]byte, 0, 1), nil
	}
	p, e = create(string(host), id)
	if e != nil {
		return nil, e
	}
	slot, e := p.Slot()
	if e != nil {
		return nil, e
	}
	data, e := json.Marshal(p)
	if e != nil {
		return nil, e
	}
	if e = Write(dir, "watch.json", data); e != nil {
		return nil, e
	}
	return slot, nil
}
