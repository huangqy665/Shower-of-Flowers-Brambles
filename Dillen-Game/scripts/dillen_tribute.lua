#!lua binary64
local function index_sites(sites)
    local by_id = {}
    for _, site in ipairs(sites) do by_id[site.id] = site end
    return by_id
end

local function areas(sites, by_id)
    local membership = {}
    for _, first in ipairs(sites) do
        if not membership[first.id] then
            local region, stack = {}, { first }
            while #stack > 0 do
                local site = stack[#stack]
                stack[#stack] = nil
                if not membership[site.id] then
                    membership[site.id] = region
                    region[#region + 1] = site
                    for index = #site.edges, 1, -1 do
                        local adjacent = site.edges[index]
                        if by_id[adjacent] and not membership[adjacent] then
                            stack[#stack + 1] = by_id[adjacent]
                        end
                    end
                end
            end
        end
    end
    return membership
end

local function first_port(region, ports)
    local best
    for _, site in ipairs(region) do
        local port = ports[site.id]
        if port then
            if best and (not port.level or not best.level) then return { kind = "unknown_port_rank" } end
            if not best or port.level > best.level then best = port end
        end
    end
    return { kind = "harbour", province = best.id }
end

local function tribute_route(frame)
    local local_sites = index_sites(frame.home)
    if not local_sites[frame.seat] then return { kind = "no_home" } end
    local home = areas(frame.home, local_sites)[frame.seat]
    local foreign = areas(frame.controlled, index_sites(frame.controlled))
    local capital = foreign[frame.capitals[1]]
    local ports, coastal = {}, {}
    for _, port in ipairs(frame.ports) do
        local region = foreign[port.id]
        if region then
            coastal[region] = true
            ports[port.id] = { id = port.id, level = port.closed > 0 and 0 or port.effective[1] }
        end
    end
    local seen, destination = {}, nil
    for _, site in ipairs(home) do
        for _, adjacent in ipairs(site.edges) do
            local region = foreign[adjacent]
            if region and not seen[region] then
                if region == capital or not coastal[region] then return { kind = "stockpile" } end
                seen[region] = true
                destination = region
            end
        end
    end
    if destination then return first_port(destination, ports) end
    return { kind = "no_way" }
end

return { tribute_route = tribute_route }
