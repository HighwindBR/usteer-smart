#!/usr/bin/env python3
"""Disposable Linux/OpenSSL experiment; no production inputs, APKs or router.
Only encrypted key and public outputs ever receive filesystem paths.
"""
import ctypes
import fcntl
import hashlib
import os
import resource
import secrets
import subprocess
import tempfile
import platform
import sys
from pathlib import Path


def run(*args, data=None, fd=None, output_fd=None, ok=True):
    r = subprocess.run(['openssl', *map(str, args)], input=data,
                       pass_fds=() if fd is None else (fd,),
                       stdout=subprocess.PIPE if output_fd is None else output_fd,
                       stderr=subprocess.PIPE, timeout=60)
    if (r.returncode == 0) != ok:
        raise RuntimeError(f'OpenSSL {args[0]} exit={r.returncode}: ' +
                           r.stderr.decode(errors='replace').strip())
    return r.stdout


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


# Linux UAPI values (not architecture-specific syscall numbers).
MFD_FLAGS = 0x0001 | 0x0002  # CLOEXEC | ALLOW_SEALING
F_ADD = getattr(fcntl, 'F_ADD_SEALS', 1033)
F_GET = getattr(fcntl, 'F_GET_SEALS', 1034)
SEALS = 0x0001 | 0x0002 | 0x0004 | 0x0008


def create_memfd():
    if len(sys.argv) > 2 or (len(sys.argv) == 2 and sys.argv[1] != '--libc'):
        raise ValueError('only --libc is accepted; no external keys or inputs')
    if sys.platform != 'linux' and sys.platform != 'android':
        raise RuntimeError('unsupported platform')
    if hasattr(os, 'memfd_create') and len(sys.argv) == 1:
        print('MEMFD_BACKEND=python', flush=True)
        fd = os.memfd_create('r24-lab', MFD_FLAGS)
    else:
        print('MEMFD_BACKEND=libc', flush=True)
        try:
            create = ctypes.CDLL(None, use_errno=True).memfd_create
        except AttributeError as exc:
            raise RuntimeError('libc memfd_create symbol unavailable; no disk fallback') from exc
        create.argtypes = (ctypes.c_char_p, ctypes.c_uint)
        create.restype = ctypes.c_int
        fd = create(b'r24-lab', MFD_FLAGS)
        if fd < 0:
            code = ctypes.get_errno()
            raise OSError(code, os.strerror(code))
    try:
        require(not os.get_inheritable(fd), 'descriptor unexpectedly inheritable')
        require(fcntl.fcntl(fd, F_GET) == 0, 'unexpected initial seals')
    except BaseException:
        os.close(fd)
        raise
    return fd


def main():
    print('PYTHON=' + platform.python_version() + ' PLATFORM=' + sys.platform + ' ARCH=' + platform.machine(), flush=True)
    print('EXECUTABLE=' + sys.executable, flush=True)
    print('OPENSSL=' + run('version').decode().strip(), flush=True)
    print('PYTHON_MEMFD=' + str(hasattr(os, 'memfd_create')), flush=True)
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    os.umask(0o077)
    password = secrets.token_hex(32).encode() + b'\n'
    with tempfile.TemporaryDirectory(prefix='r24-fd-lab-') as work:
        d = Path(work)
        encrypted, public, message, sig = (d / n for n in
                                            ('encrypted.pem', 'public.pem', 'message', 'signature'))
        # Generate directly into a pipe, then encrypt. No plain key file.
        gen = subprocess.Popen(['openssl', 'genpkey', '-algorithm', 'RSA',
                                '-pkeyopt', 'rsa_keygen_bits:3072'],
                               stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        try:
            # Use a separate anonymous pipe for the disposable password.
            rd, wr = os.pipe()
            try:
                os.write(wr, password)
                os.close(wr)
                wr = None
                enc = subprocess.run(['openssl', 'pkcs8', '-topk8', '-v2', 'aes-256-cbc',
                                      '-v2prf', 'hmacWithSHA256', '-iter', '600000',
                                      '-passout', f'fd:{rd}', '-out', str(encrypted)],
                                     stdin=gen.stdout, pass_fds=(rd,), capture_output=True, timeout=60)
                require(enc.returncode == 0, 'encryption failed')
                require(gen.wait(timeout=60) == 0, 'key generation failed')
            finally:
                os.close(rd)
                if wr is not None:
                    os.close(wr)
        finally:
            gen.stdout.close()
            if gen.poll() is None:
                gen.kill()
            gen.wait()
        require(gen.returncode == 0, 'key generation failed')
        require(encrypted.read_bytes().startswith(b'-----BEGIN ENCRYPTED PRIVATE KEY-----\n'), 'not encrypted')
        run('pkey', '-in', encrypted, '-passin', 'stdin', '-check', '-noout', data=password)
        run('pkey', '-in', encrypted, '-passin', 'stdin', '-pubout', '-out', public, data=password)
        print('PASS disposable encrypted RSA-3072 and public identity')
        fd = create_memfd()
        try:
            path = f'/proc/self/fd/{fd}'
            run('pkey', '-in', encrypted, '-passin', 'stdin',
                data=b'wrong-password\n', output_fd=fd, ok=False)
            require(os.fstat(fd).st_size == 0, 'wrong password left nonempty descriptor')
            print('PASS wrong password rejected')
            run('pkey', '-in', encrypted, '-passin', 'stdin', data=password, output_fd=fd)
            print('PASS OpenSSL stdout to anonymous descriptor', flush=True)
            os.lseek(fd, 0, os.SEEK_SET)
            require(os.fstat(fd).st_size > 0, 'empty descriptor')
            seals = SEALS
            fcntl.fcntl(fd, F_ADD, seals)
            require(fcntl.fcntl(fd, F_GET) == seals, 'descriptor not sealed')
            try:
                os.write(fd, b'x')
            except PermissionError:
                pass
            else:
                raise RuntimeError('sealed descriptor writable')
            expected = run('pkey', '-pubin', '-in', public, '-outform', 'DER')
            print('CHECK OpenSSL reopening inherited descriptor', flush=True)
            actual = run('pkey', '-in', path, '-pubout', '-outform', 'DER', fd=fd)
            require(hashlib.sha256(expected).digest() == hashlib.sha256(actual).digest(), 'identity mismatch')
            print('PASS sealed anonymous descriptor and identity match')
            message.write_bytes(b'R24 LAB ONLY - not a production manifest\n')
            run('dgst', '-sha256', '-sign', path, '-out', sig, message, fd=fd)
            run('dgst', '-sha256', '-verify', public, '-signature', sig, message)
            print('PASS signature through inherited anonymous descriptor')
            run('pkey', '-in', path, '-pubout', ok=False)
            print('PASS descriptor unavailable to child without explicit inheritance')
            message.write_bytes(b'modified')
            run('dgst', '-sha256', '-verify', public, '-signature', sig, message, ok=False)
            print('PASS tampered message rejected')
        finally:
            os.close(fd)
        try:
            os.fstat(fd)
        except OSError:
            pass
        else:
            raise RuntimeError('descriptor still open')
        require({p.name for p in d.iterdir()} == {'encrypted.pem', 'public.pem', 'message', 'signature'}, 'unexpected files')
        print('PASS descriptor closed; no plaintext key file in workdir')
    require(not d.exists(), 'temporary directory remains')
    print('PASS disposable files removed; NO_PRODUCTION_SIGNING')


if __name__ == '__main__':
    main()
