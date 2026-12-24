#include "map_area_layout.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace dillen::map_native {

namespace {

using Point = std::complex<double>;

struct Segment
{
    Point first, last;
    double Length() const { return std::abs(last - first); }
    Point Middle() const { return (first + last) * 0.5; }
};

Point EndControl(Point outer, Point middle, Point opposite)
{
    return outer + std::polar(std::abs(outer - middle),
        2 * std::arg(outer - middle) - std::arg(middle - opposite));
}

Point Sample(Point before, Point start, Point end, Point after, double param)
{
    const auto incoming = (end - before) * 0.5;
    const auto outgoing = (after - start) * 0.5;
    const double reverse = 1 - param;
    return start + (end - start) * (param * param * (1 + 2 * reverse))
        + (incoming * reverse - outgoing * param) * (param * reverse);
}

}

void AreaLayout::Bounds::Include(int column, int row)
{
    left = std::min(left, column);
    right = std::max(right, column);
    bottom = std::min(bottom, row);
    top = std::max(top, row);
}

std::uint16_t AreaLayout::At(int column, int row) const
{
    return raster_->indices[static_cast<std::size_t>(raster_->height - 1 - row) * raster_->width + column];
}

void AreaLayout::Bind(const presentation::MapIndexRaster& raster, const Cells& water, const Cells& blocked)
{
    if (raster_ != &raster)
    {
        raster_ = &raster;
        const int width = static_cast<int>(raster.width), height = static_cast<int>(raster.height);
        bounds_.assign(raster.provinceCount + 1, {width, height, -1, -1});
        marks_.assign(bounds_.size(), 0);
        water_.clear();
        for (int row = 0; row < height; ++row)
            for (int column = 0; column < width; ++column)
                bounds_.at(At(column, row)).Include(column, row);
    }
    std::vector<bool> nextWater(bounds_.size());
    for (auto cell : water) nextWater.at(cell) = true;
    if (water_ != nextWater)
    {
        moments_.assign(bounds_.size(), std::nullopt);
        water_.swap(nextWater);
    }
    blocked_.assign(bounds_.size(), false);
    for (auto cell : blocked) blocked_.at(cell) = true;
}

void AreaLayout::NextGeneration()
{
    if (++generation_ != 0) return;
    std::fill(marks_.begin(), marks_.end(), 0);
    ++generation_;
}

AreaLayout::Cells AreaLayout::Connected(std::uint32_t anchor, const Cells& members, const std::vector<Cells>& links)
{
    Cells cells{anchor};
    NextGeneration();
    for (const auto member : members)
        if (!water_.at(member)) marks_[member] = generation_;
    marks_.at(anchor) = 0;
    for (std::size_t next = 0; next < cells.size(); ++next)
        for (const auto neighbor : links.at(cells[next]))
            if (marks_.at(neighbor) == generation_)
            {
                marks_[neighbor] = 0;
                cells.push_back(neighbor);
            }
    return cells;
}

const AreaLayout::Moments& AreaLayout::Measure(std::uint32_t cell)
{
    auto& cached = moments_.at(cell);
    if (cached) return *cached;
    const auto& box = bounds_[cell];
    Moments sample{{box.right, box.top, box.left, box.bottom}};
    for (int row = box.bottom; row <= box.top; row += 2)
        for (int column = box.left; column <= box.right; column += 2)
        {
            const auto hit = At(column, row);
            if (hit != cell && !water_[hit]) continue;
            sample.extent.Include(column, row);
            ++sample.count;
            sample.sumX += column;
            sample.sumY += row;
            sample.sumXX += double(column) * column;
            sample.sumYY += double(row) * row;
            sample.sumXY += double(column) * row;
        }
    return cached.emplace(sample);
}

std::vector<AreaGlyph> AreaLayout::Lay(const Cells& cells, const desktop::DesktopGlyphRun& run)
{
    if (!raster_ || cells.empty() || run.glyphs.empty() || run.metrics.lineHeight <= 0) return {};
    const int width = static_cast<int>(raster_->width), height = static_cast<int>(raster_->height);
    Bounds extent{width, height, -1, -1};
    NextGeneration();
    double count = 0, sumX = 0, sumY = 0, sumXX = 0, sumXY = 0, sumYY = 0;
    for (auto cell : cells)
    {
        if (marks_.at(cell) == generation_) continue;
        marks_[cell] = generation_;
        const auto& sample = Measure(cell);
        if (!sample.count) continue;
        extent.Include(sample.extent.left, sample.extent.bottom);
        extent.Include(sample.extent.right, sample.extent.top);
        count += sample.count;
        sumX += sample.sumX;
        sumY += sample.sumY;
        sumXX += sample.sumXX;
        sumYY += sample.sumYY;
        sumXY += sample.sumXY;
    }
    if (!count) return {};
    const auto trim = [&](Point start, Point end, bool crossWater) -> std::optional<Segment> {
        if (!std::isfinite(std::abs(start) + std::abs(end)) || std::abs(start) > 1e8 || std::abs(end) > 1e8) return {};
        int column = static_cast<int>(start.real()), row = static_cast<int>(start.imag());
        const int lastX = static_cast<int>(end.real()), lastY = static_cast<int>(end.imag());
        const int across = std::abs(lastX - column), down = std::abs(lastY - row);
        if (std::max(across, down) >= 256000) return {};
        const int stepX = column < lastX ? 1 : -1, stepY = row < lastY ? 1 : -1;
        int balance = across - down;
        std::optional<Segment> best;
        bool started = false, beyond = false;
        int current = 0, longest = 0;
        Point first;
        for (;;)
        {
            const bool valid = column >= 0 && column < width && row >= 0 && row < height;
            const auto cell = valid ? At(column, row) : 0;
            const bool inside = marks_[cell] == generation_;
            if (inside)
            {
                if (beyond) return {};
                started = true;
            }
            if (started && !valid) beyond = true;
            const bool allowed = cell && (water_[cell] ? crossWater : inside || !blocked_[cell]);
            if (started && allowed)
            {
                const Point point{double(column), double(row)};
                if (current++ == 0) first = point;
                if (inside && current > longest)
                {
                    longest = current;
                    best = Segment{first, point};
                }
            }
            else current = 0;
            if (column == lastX && row == lastY) break;
            const int error = balance * 2;
            if (error >= -down) { column += stepX; balance -= down; }
            if (error <= across) { row += stepY; balance += across; }
        }
        return best;
    };

    const double meanX = sumX / count, meanY = sumY / count;
    const double covariance = sumXY - sumX * meanY;
    std::optional<Segment> axis;
    if (sumXX > sumX * meanX)
    {
        const auto fit = [&](double column) { return Point{column, meanY + (column - meanX) * covariance / (sumXX - sumX * meanX)}; };
        axis = trim(fit(extent.left), fit(extent.right), true);
    }
    if (sumYY > sumY * meanY)
    {
        const auto fit = [&](double row) { return Point{meanX + (row - meanY) * covariance / (sumYY - sumY * meanY), row}; };
        auto vertical = trim(fit(extent.bottom), fit(extent.top), true);
        if (vertical && (!axis || vertical->Length() >= axis->Length())) axis = vertical;
    }
    if (!axis || axis->Length() < 6.0 * run.glyphs.size()) return {};
    if (axis->last.real() < axis->first.real()) std::swap(axis->first, axis->last);
    const double length = axis->Length();
    double span = 0;
    for (const auto& glyph : run.glyphs) span += glyph.advance;
    if (span <= 0) return {};
    const double size = std::min({10 * length / span, 40 * count / length / run.metrics.lineHeight, 25.0});
    if (size < 2.5) return {};
    const double gaps = double(run.glyphs.size() - 1);
    const double extra = gaps && run.space > 0
        ? run.space * std::clamp(std::ceil((11 * length / size - span) / (run.space * gaps)), 0.0, 64.0) : 0;
    const auto direction = (axis->last - axis->first) / length;
    const Point normal{-direction.imag(), direction.real()};
    const double scale = size * 0.05;
    const Point origin = axis->Middle() - normal * (0.02 * run.metrics.lineHeight * size);
    double advance = -0.5 * (span + extra * gaps);
    std::vector<AreaGlyph> placed;
    std::vector<std::size_t> indices;
    for (std::size_t index = 0; index < run.glyphs.size(); ++index)
    {
        const auto& glyph = run.glyphs[index];
        if (glyph.height && glyph.width)
        {
            const double along = advance + glyph.bearingX + glyph.width * 0.5;
            const double up = run.metrics.lineHeight - run.metrics.ascender + glyph.bearingY - glyph.height * 0.5;
            placed.push_back({run.texture, {glyph.atlasX, glyph.atlasY, glyph.width, glyph.height},
                origin + (direction * along + normal * up) * scale, direction * scale});
            indices.push_back(index);
        }
        advance += glyph.advance + extra;
    }
    if (placed.size() < 2 || std::abs(axis->first.imag() - axis->last.imag()) <= 0.1) return placed;

    const double slope = -direction.real() / direction.imag();
    Point first, last, average;
    for (std::size_t index = 0; index < placed.size(); ++index)
    {
        const auto centre = placed[index].centre;
        const auto across = [&](double column) { return Point{column, centre.imag() + slope * (column - centre.real())}; };
        const auto cut = trim(across(extent.left), across(extent.right), false);
        last = cut ? cut->Middle() : centre;
        if (!index) first = last;
        average += last;
    }
    average /= double(placed.size());
    auto before = EndControl(first, average, last), after = EndControl(last, average, first);
    if (before.real() > after.real())
    {
        std::swap(first, last);
        std::swap(before, after);
    }
    for (std::size_t index = 0; index < placed.size(); ++index)
    {
        const double progress = 2.0 * indices[index] / gaps;
        const auto point = [&](double offset) {
            return progress <= 1 ? Sample(before, first, average, last, offset)
                                 : Sample(first, average, last, after, offset);
        };
        const double local = progress <= 1 ? progress : progress - 1;
        auto& glyph = placed[index];
        glyph.centre = point(local);
        const auto delta = local > 0.5 ? glyph.centre - point(local - 0.01) : point(local + 0.01) - glyph.centre;
        if (std::abs(delta) > 0) glyph.tangent = delta * (scale / std::abs(delta));
    }
    return placed;
}

}
