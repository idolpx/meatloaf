' Meatloaf - A Commodore 64/128 multi-device emulator
' https://github.com/idolpx/meatloaf
' Copyright(C) 2026 James Johnston
'
' Meatloaf is free software : you can redistribute it and/or modify
' it under the terms of the GNU General Public License as published by
' the Free Software Foundation, either version 3 of the License, or
' (at your option) any later version.
'
' Meatloaf is distributed in the hope that it will be useful,
' but WITHOUT ANY WARRANTY; without even the implied warranty of
' MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
' GNU General Public License for more details.
'
' You should have received a copy of the GNU General Public License
' along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

' Meatloaf Player: plays the link Meatloaf hands it. Launch parameters and ECP input events
' (POST :8060/input?...) carry the same fields: u (link), t (v video / a audio / i image),
' seek (seconds), cmd (pause / resume / stop). Network work happens here, on the main thread:
' SceneGraph's render thread may not use roUrlTransfer.

sub Main(args as Dynamic)
    screen = CreateObject("roSGScreen")
    port = CreateObject("roMessagePort")
    screen.SetMessagePort(port)
    scene = screen.CreateScene("MainScene")
    screen.Show()
    inp = CreateObject("roInput")
    inp.SetMessagePort(port)
    scene.cmd = resolveType(args)
    while true
        msg = wait(0, port)
        t = type(msg)
        if t = "roSGScreenEvent"
            if msg.IsScreenClosed() then return
        else if t = "roInputEvent"
            scene.cmd = resolveType(msg.GetInfo())
        end if
    end while
end sub

' A link with no t: ask the server what it is (HEAD, then a one-byte ranged GET).
function resolveType(c as Dynamic) as Dynamic
    if c = invalid or c.u = invalid or c.u = "" or c.t <> invalid then return c
    ct = contentType(c.u, true)
    if ct = "" then ct = contentType(c.u, false)
    ct = LCase(ct)
    if Left(ct, 6) = "image/"
        c.t = "i"
    else if Left(ct, 6) = "audio/" or Left(ct, 15) = "application/ogg"
        c.t = "a"
    else
        c.t = "v"
    end if
    return c
end function

function contentType(url as String, head as Boolean) as String
    x = CreateObject("roUrlTransfer")
    port = CreateObject("roMessagePort")
    x.SetMessagePort(port)
    x.SetUrl(url)
    x.SetCertificatesFile("common:/certs/ca-bundle.crt")
    x.InitClientCertificates()
    x.EnableFreshConnection(true)
    if head
        ok = x.AsyncHead()
    else
        x.AddHeader("Range", "bytes=0-0")
        ok = x.AsyncGetToString()
    end if
    if not ok then return ""
    msg = wait(5000, port)
    if type(msg) <> "roUrlEvent"
        x.AsyncCancel()
        return ""
    end if
    h = msg.GetResponseHeaders()
    if h = invalid then return ""
    for each k in h
        if LCase(k) = "content-type" then return h[k]
    end for
    return ""
end function
