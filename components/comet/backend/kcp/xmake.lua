package("xos_comet_kcp")
    set_description("KCP 1.7 with allocation failures returned to the Comet worker")
    set_license("MIT")
    add_urls("https://github.com/skywind3000/kcp/archive/refs/tags/$(version).tar.gz")
    add_versions("1.7", "b4d26994d95599ab0c44e1f93002f9fda275094a879d66c192d79d596529199e")
    add_links("kcp")
    on_install(function (package)
        local source = io.readfile("ikcp.c"):gsub("\r\n", "\n")
        local function replace(old, new)
            local first, last = source:find(old, 1, true)
            assert(first, "KCP 1.7 allocation handling patch no longer matches")
            source = source:sub(1, first - 1) .. new .. source:sub(last + 1)
        end
        -- Upstream can abort or dereference a null allocation in its send/receive paths.
        replace("\t\t\t\tassert(seg);\n", "")
        replace("\t\tassert(seg);\n", "")
        replace("static void ikcp_ack_push", "static int ikcp_ack_push")
        replace("\t\t\tassert(acklist != NULL);\n\t\t\tabort();", "\t\t\treturn -5;")
        replace("\tkcp->ackcount++;\n}", "\tkcp->ackcount++;\n\treturn 0;\n}")
        replace("\t\t\t\tikcp_ack_push(kcp, sn, ts);", [[
				if (ikcp_ack_push(kcp, sn, ts) != 0) return -5;]])
        replace("seg = ikcp_segment_new(kcp, len);\n\t\t\t\t\tseg->conv", [[
seg = ikcp_segment_new(kcp, len);
					if (seg == NULL) return -5;
					seg->conv]])
        io.writefile("ikcp.c", source)
        io.writefile("xmake.lua", [[
            add_rules("mode.debug", "mode.release")
            target("kcp")
                set_kind("static")
                add_files("ikcp.c")
                add_headerfiles("ikcp.h")
            target_end()
        ]])
        import("package.tools.xmake").install(package)
    end)
package_end()
